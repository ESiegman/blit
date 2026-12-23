#include "checkpointdesign.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <utility>

#include "hdlexpr.hpp"
#include "hdlindex.hpp"
#include "hdltokens.hpp"
#include "rtlcheck.hpp"
#include "rtlmodel.hpp"
#include "rtlwidth.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using Tok = HdlTok;
using Defines = std::map<std::string, std::string, std::less<>>;

constexpr size_t kMostSources = 5000;

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

std::string without_spaces(std::string_view s) {
    std::string out;
    for (const char c : s)
        if (!std::isspace(static_cast<unsigned char>(c))) out += c;
    return out;
}

// (FNV-1a: a data file's contents, only ever compared with themselves.)
u64 sum_of(std::string_view s) {
    u64 h = 0xcbf29ce484222325ull;
    for (const char c : s) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3ull;
    return h;
}

// The names in quotes after each use of a word ($readmemh, `include).
std::vector<std::string> quoted_after(std::string_view text, std::string_view word) {
    std::vector<std::string> out;
    for (size_t at = text.find(word); at != std::string_view::npos; at = text.find(word, at + 1)) {
        size_t k = at + word.size();
        while (k < text.size() && (text[k] == ' ' || text[k] == '\t' || text[k] == '(' || (word[0] == '$' && word_char(text[k])))) ++k;
        if (k >= text.size() || text[k] != '"') continue;
        const size_t end = text.find('"', k + 1);
        if (end != std::string_view::npos) out.emplace_back(text.substr(k + 1, end - k - 1));
    }
    return out;
}

std::string from(const std::string& dir, const std::string& path) { return path.starts_with('/') || dir.empty() ? path : dir + "/" + path; }

}  // namespace

// ---------------------------------------------------------------- the sources

CheckpointSources checkpoint_sources(const FileList& list, const std::string& root, const std::function<bool(const std::string&, std::string*)>& read) {
    CheckpointSources out;
    std::set<std::string> have;
    auto add = [&](CheckpointSource::Kind kind, const std::string& path) {
        if (out.size() >= kMostSources || have.contains(path)) return have.contains(path);
        CheckpointSource s{.kind = kind, .path = path, .text = {}};
        if (!read(path, &s.text)) return false;
        if (kind == CheckpointSource::kData) s.text = hex_u64(sum_of(s.text), 16);
        have.insert(path);
        out.push_back(std::move(s));
        return true;
    };
    for (const std::string& f : list.files) add(CheckpointSource::kFile, f);
    for (const std::string& f : list.libfiles) add(CheckpointSource::kFile, f);
    // The library folders' modules: those named in a source read so far that have a file there.
    if (!list.libdirs.empty()) {
        std::vector<std::string> exts = list.libexts;
        if (exts.empty()) exts = {".v"};
        std::set<std::string, std::less<>> asked;
        for (size_t i = 0; i < out.size(); ++i) {
            const HdlFileIndex ix = hdl_index_file(out[i].path, out[i].text);
            for (const std::string& m : ix.instantiated) {
                if (!asked.insert(m).second) continue;
                bool found = false;
                for (const std::string& d : list.libdirs)
                    for (const std::string& e : exts) found = found || add(CheckpointSource::kFile, d + "/" + m + e);
            }
        }
    }
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i].kind == CheckpointSource::kData) continue;
        const std::string text = out[i].text, dir(path_dir(out[i].path));
        for (const std::string& name : quoted_after(text, "`include")) {
            const size_t had = out.size();
            bool found = add(CheckpointSource::kIncluded, from(dir, name));
            for (const std::string& d : list.incdirs) found = found || add(CheckpointSource::kIncluded, from(d, name));
            if (!found) add(CheckpointSource::kIncluded, from(root, name));
            if (out.size() > had) out.back().as = name;
        }
        for (const std::string& name : quoted_after(text, "$readmem")) add(CheckpointSource::kData, from(root, name));
    }
    return out;
}

std::string checkpoint_pack(const CheckpointSources& all) {
    std::string out;
    for (const CheckpointSource& s : all) out += std::string(s.kind == CheckpointSource::kFile ? "file " : s.kind == CheckpointSource::kIncluded ? "included " : "data ") + std::to_string(s.text.size()) + " " + s.path + "\n" + s.text + "\n";
    return out;
}

CheckpointSources checkpoint_unpack(std::string_view t) {
    CheckpointSources out;
    while (!t.empty()) {
        const size_t line = t.find('\n'), a = t.find(' '), b = a == std::string_view::npos ? a : t.find(' ', a + 1);
        if (line == std::string_view::npos || b == std::string_view::npos || b > line) return {};
        size_t n = 0;
        for (const char c : t.substr(a + 1, b - a - 1)) n = n * 10 + static_cast<size_t>(c - '0');
        if (n > t.size() || line + 1 + n + 1 > t.size()) return {};
        const std::string_view kind = t.substr(0, a);
        out.push_back({kind == "file" ? CheckpointSource::kFile : kind == "included" ? CheckpointSource::kIncluded : CheckpointSource::kData, std::string(t.substr(b + 1, line - b - 1)),
                       std::string(t.substr(line + 1, n)), {}});
        t.remove_prefix(line + 1 + n + 1);
    }
    return out;
}

std::string verilog_active(std::string_view s, Defines* defines, std::vector<VerilogInclude>* includes) {
    std::string out(s);
    struct Arm {
        bool on, taken, outer;
    };
    std::vector<Arm> arms;
    auto reading = [&] { return arms.empty() || (arms.back().on && arms.back().outer); };
    auto blank = [&](size_t a, size_t b) {
        for (size_t k = a; k < b && k < out.size(); ++k)
            if (out[k] != '\n') out[k] = ' ';
    };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        const size_t start = i;
        if (s.substr(i, 2) == "//") {
            i = std::min(s.find('\n', i), s.size());
        } else if (s.substr(i, 2) == "/*") {
            const size_t e = s.find("*/", i + 2);
            i = e == std::string_view::npos ? s.size() : e + 2;
        } else if (c == '"') {
            for (++i; i < s.size() && s[i] != '"' && s[i] != '\n'; ++i)
                if (s[i] == '\\') ++i;
            i = std::min(i + 1, s.size());
        } else if (c == '`') {
            for (++i; i < s.size() && word_char(s[i]);) ++i;
            const std::string_view word = s.substr(start + 1, i - start - 1);
            size_t b = i;
            while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) ++b;
            size_t e = b;
            while (e < s.size() && word_char(s[e])) ++e;
            const std::string name(s.substr(b, e - b));
            if (word == "ifdef" || word == "ifndef") {
                const bool on = defines->contains(name) == (word == "ifdef");
                arms.push_back({on, on, reading()});
                i = e;
            } else if (word == "elsif" && !arms.empty()) {
                Arm& a = arms.back();
                a.on = !a.taken && defines->contains(name);
                a.taken |= a.on;
                i = e;
            } else if (word == "else" && !arms.empty()) {
                arms.back().on = !arms.back().taken, arms.back().taken = true;
            } else if (word == "endif") {
                if (!arms.empty()) arms.pop_back();
            } else if (word == "define" || word == "undef" || word == "include" || word == "timescale" || word == "default_nettype" || word == "line") {
                size_t end = e;
                while (end < s.size() && s[end] != '\n') {
                    if (s[end] == '\\' && end + 1 < s.size()) ++end;
                    ++end;
                }
                end = std::min(end, s.size());
                if (reading() && word == "define") (*defines)[name] = std::string(str_trim(s.substr(e, end - e)));
                if (reading() && word == "undef")
                    if (const auto it = defines->find(name); it != defines->end()) defines->erase(it);
                if (reading() && word == "include" && includes)
                    if (const std::vector<std::string> q = quoted_after(s.substr(start, end - start), "`include"); !q.empty()) includes->push_back({q[0], start});
                i = end;
            } else {
                if (!reading()) blank(start, i);
                continue;  // (a macro's use)
            }
            blank(start, i);
            continue;
        } else {
            ++i;
        }
        if (!reading()) blank(start, i);
    }
    return out;
}

// ---------------------------------------------------------------- one module

namespace {

struct Source {
    const CheckpointSource* of = nullptr;
    std::string active;
    std::vector<Tok> t;
    std::vector<VerilogInclude> includes;
    RtlFile rtl;
};
// Where a module is: its tokens [from, to), from `module` to past its end.
struct Place {
    size_t source = 0, from = 0, to = 0;
};

std::string words_of(const std::vector<Tok>& t, size_t a, size_t b) {
    std::string out;
    for (size_t i = a; i < b && i < t.size(); ++i) (out += t[i].text) += ' ';
    return out;
}

// Words with the strings between them (which the tokens leave out).
std::string words_with_strings(const Source& s, size_t a, size_t b) {
    std::string out = words_of(s.t, a, b);
    if (a >= s.t.size() || b == 0 || a >= b) return out;
    const std::string_view text = std::string_view(s.active).substr(s.t[a].off, s.t[std::min(b, s.t.size()) - 1].end - s.t[a].off);
    for (size_t i = 0; i < text.size();) {
        if (text.substr(i, 2) == "//") i = std::min(text.find('\n', i), text.size());
        else if (text.substr(i, 2) == "/*") i = std::min(text.find("*/", i + 2), text.size() - 1) + 1;
        else if (text[i] == '"') {
            const size_t e = std::min(text.find('"', i + 1), text.size() - 1);
            (out += text.substr(i, e - i + 1)) += ' ';
            i = e + 1;
        } else if (text[i] == '`') {  // (and the macros used)
            size_t e = i + 1;
            while (e < text.size() && word_char(text[e])) ++e;
            (out += text.substr(i, e - i)) += ' ';
            i = e;
        } else ++i;
    }
    return out;
}

bool reset_name(std::string_view n) {
    const std::string l = str_lower(n);
    return l.find("rst") != std::string::npos || l.find("reset") != std::string::npos || l.find("clear") != std::string::npos;
}

// The signal a condition is only of: rst, !rst_n, ~rst_n, rst_n == 0 ("": it is more than that).
std::string only_signal(const RtlExpr& e) {
    if (e.op == RtlExpr::Op::kSignal) return e.path;
    if (e.op == RtlExpr::Op::kNot && e.kids.size() == 1) return only_signal(e.kids[0]);
    return {};
}

std::string root_name(const std::string& path) { return path.substr(0, path.find('.')); }

// The words of a source from a place on: a statement's, to its ;, or an
// expression's, to what closes the brackets it is in.
struct Text {
    const std::vector<Tok>* t = nullptr;
    size_t from = 0, to = 0;  // (its module's)

    std::string operator()(u32 line, u32 col) const {
        size_t i = static_cast<size_t>(std::ranges::lower_bound(t->begin() + static_cast<std::ptrdiff_t>(from), t->begin() + static_cast<std::ptrdiff_t>(to), std::pair(line, col), {},
                                                               [](const Tok& x) { return std::pair(x.line, x.col); }) - t->begin());
        std::string out;
        for (int deep = 0; i < to; ++i) {
            const std::string& w = (*t)[i].text;
            if (w == "(" || w == "[" || w == "{") ++deep;
            else if ((w == ")" || w == "]" || w == "}") && --deep < 0) break;
            else if (deep == 0 && (w == ";" || w == ":")) break;
            out += w;
        }
        return out;
    }
};

// What gives each variable its value in a body: its assignments, each with what it is under.
void given_by(const std::vector<RtlStmt>& body, const Text& text, const std::string& under, std::map<std::string, std::string>* out) {
    auto name = [](const RtlExpr& e) { return e.path.substr(0, e.path.find('.')); };
    for (const RtlStmt& s : body) {
        if (!s.targets.empty()) {
            const std::string value = under + text(s.line, s.col) + ";";
            for (const RtlExpr& t : s.targets) {
                if (t.op != RtlExpr::Op::kJoin) (*out)[name(t)] += value;
                for (const RtlExpr& k : t.kids)
                    if (t.op == RtlExpr::Op::kJoin) (*out)[name(k)] += value;
            }
        }
        std::string here = under + (s.arms.empty() ? std::string() : text(s.line, s.col).substr(0, 4000));
        if (s.kind == RtlStmt::Kind::kIf) here = under;  // (its first condition is its first arm's)
        for (const RtlArm& a : s.arms) {
            std::string when = here + "?";
            for (const RtlExpr& e : a.when) when += (e.shown.empty() ? text(e.line, e.col) : without_spaces(e.shown)) + ",";
            given_by(a.body, text, when, out);
            if (s.kind == RtlStmt::Kind::kIf) here = when + "!";  // (an else is under what comes before it)
        }
    }
}

template <class F> void each_target(const std::vector<RtlStmt>& body, const F& f) {
    for (const RtlStmt& s : body) {
        for (const RtlExpr& t : s.targets) {
            if (t.op == RtlExpr::Op::kJoin)
                for (const RtlExpr& k : t.kids) f(k, s);
            else f(t, s);
        }
        for (const RtlArm& a : s.arms) each_target(a.body, f);
    }
}

// Whether every way through `body` gives `name` a value (all of it).
bool always_given(const std::vector<RtlStmt>& body, const std::string& name) {
    for (const RtlStmt& s : body) {
        for (const RtlExpr& t : s.targets) {
            if (t.path == name && t.part.empty()) return true;
            for (const RtlExpr& k : t.kids)
                if (t.op == RtlExpr::Op::kJoin && k.path == name && k.part.empty()) return true;
        }
        if (s.kind != RtlStmt::Kind::kIf && s.kind != RtlStmt::Kind::kCase) continue;
        const bool covers = s.kind == RtlStmt::Kind::kIf ? !s.arms.empty() && s.arms.back().when.empty() : s.full;
        if (covers && std::ranges::all_of(s.arms, [&](const RtlArm& a) { return always_given(a.body, name); })) return true;
    }
    return false;
}

std::string width_text(const RtlWidth& w) {
    std::string out = w.type;
    for (const std::string& p : w.packed) out += "[" + without_spaces(p) + "]";
    if (!w.array.empty()) out += " x";
    for (const std::string& p : w.array) out += "[" + without_spaces(p) + "]";
    if (!w.fields.empty()) {
        out += w.either ? "union{" : "{";
        for (const RtlWidth& f : w.fields) out += f.name + ":" + width_text(f) + ";";
        out += "}";
    }
    return out;
}

// Whether a declaration holds what has no fixed bits: a queue, a dynamic or
// associative array, a struct whose fields are variables of their own.
bool loose_width(const RtlWidth& w, const RtlTypes& types, int deep = 0) {
    for (const std::string& a : w.array)
        if (const std::string x = without_spaces(a); x.empty() || x[0] == '$' || x == "*" || x == "string" || x == "int") return true;
    if (!w.fields.empty() && !w.side_by_side && !w.either) return true;
    if (deep < 8 && w.fields.empty() && !w.type.empty())
        if (const auto it = types.find(w.type); it != types.end()) return loose_width(it->second, types, deep + 1);
    return false;
}

struct Reading {
    CheckpointDesign out;
    std::vector<Source> sources;
    std::map<std::string, Place> places;
    std::map<std::string, const RtlModule*> logic;
    HdlIndex ix;
    RtlTypes types;
    std::map<std::string, std::string> why;  // (a module's own reason not to be saved; "" none)
    std::map<std::string, std::map<std::string, std::string>> values;  // (a testbench's module's parameters)
    std::map<std::string, std::string> refused;                        // (the first reason of a module that is in the testbench's part)

    std::string shown(const std::string& file, u32 line) const { return std::string(path_base(file)) + ":" + std::to_string(line); }
    std::string at(const Place& p, size_t tok) const { return shown(sources[p.source].of->path, sources[p.source].t[tok].line); }

    HdlExpr::Lookup lookup(const HdlModule& m, std::map<std::string, std::string> given = {}) const {
        return [this, &m, given = std::move(given)](const std::string& n, u64* v) {
            std::set<std::string> asking;
            std::function<bool(const std::string&, u64*)> value = [&](const std::string& name, u64* x) {
                if (rtl_constant(out.constants, name, x)) return true;
                if (!asking.insert(name).second) return false;
                bool ok = false;
                if (const auto g = given.find(name); g != given.end()) {
                    HdlExpr e;
                    ok = e.parse(g->second, nullptr) && e.eval(value, x);
                } else {
                    for (const HdlParam& p : m.params)
                        if (p.name == name && !ok)
                            if (const std::optional<i64> got = rtl_number(p.value, types, value)) *x = static_cast<u64>(*got), ok = true;
                }
                asking.erase(name);
                return ok;
            };
            return value(n, v);
        };
    }

    // ------------------------------------------------ why a module's state is not all in its variables

    std::string own_why(const std::string& name) const {
        const auto found = places.find(name);
        if (found == places.end()) return name + " is not among the sources";
        const Place& p = found->second;
        const std::vector<Tok>& t = sources[p.source].t;
        static const std::set<std::string_view> kCalls = {"$random", "$urandom", "$urandom_range", "$fopen", "$fgetc", "$fgets", "$fscanf", "$fread", "$feof", "$system", "$ungetc",
                                                          "$fseek", "$ftell", "$rewind", "$dist_uniform", "$dist_normal", "$dist_exponential", "$dist_poisson", "$dist_chi_square", "$dist_t", "$dist_erlang"};
        static const std::set<std::string_view> kWords = {"wait", "fork", "force", "release", "deassign", "class", "event", "string", "chandle", "mailbox", "semaphore", "randomize", "program", "forever"};
        static const std::set<std::string_view> kPast = {"$past", "$rose", "$fell", "$stable", "$changed", "$sampled"};
        bool asserts = false;  // (in an assertion, a property or a sequence)
        for (size_t i = p.from; i < p.to; ++i) {
            const std::string& w = t[i].text;
            if (w == "assert" || w == "assume" || w == "cover" || w == "property" || w == "sequence") asserts = true;
            else if (w == ";" || w == "endproperty" || w == "endsequence") asserts = false;
            if (w == "#" && !(asserts && i + 1 < p.to && t[i + 1].text == "#") && !(asserts && t[i - 1].text == "#")) {
                const Tok& before = t[i - 1];
                const bool params = i + 1 < p.to && t[i + 1].text == "(" && ((before.ident && !verilog_keyword(before.text)) || (before.text == ";" && i < p.from + 40));
                if (!params) return at(p, i) + " has a delay";
            }
            if (kCalls.contains(w)) return at(p, i) + " uses " + w;
            if (kWords.contains(w)) return at(p, i) + " has " + (w == "event" ? "an " : "a ") + w;
            if (kPast.contains(w) && !asserts) return at(p, i) + " looks at an earlier cycle with " + w;
            if ((w == "import" || w == "export") && i + 1 < p.to && (t[i + 1].text == "function" || t[i + 1].text == "task" || t[i + 1].text == "pure" || t[i + 1].text == "context")) return at(p, i) + " calls C";
        }
        const auto rtl = logic.find(name);
        if (rtl != logic.end()) {
            for (const RtlProcess& q : rtl->second->processes)
                if (q.timed) return shown(sources[p.source].of->path, q.line) + " waits inside a block";
            for (const auto& [n, w] : rtl->second->widths) {
                if (loose_width(w, types)) return name + "." + n + " has no fixed number of bits";
            }
        }
        // (An initial block that waits for something.)
        for (size_t i = p.from; i < p.to; ++i) {
            if (t[i].text != "initial" && t[i].text != "final") continue;
            const size_t end = statement_end(t, i + 1, p.to);
            for (size_t k = i + 1; k < end; ++k)
                if (t[k].text == "@" || t[k].text == "->") return at(p, k) + " waits in an initial block";
        }
        return {};
    }

    static size_t statement_end(const std::vector<Tok>& t, size_t i, size_t stop) {
        int deep = 0;
        for (; i < stop; ++i) {
            const std::string& w = t[i].text;
            if (w == "begin" || w == "fork" || w == "case" || w == "casez" || w == "casex") ++deep;
            else if (w == "end" || w == "join" || w == "join_any" || w == "join_none" || w == "endcase") {
                if (--deep <= 0 && !(i + 1 < stop && t[i + 1].text == "else")) return i + 1;
            } else if (w == "(" || w == "[" || w == "{") i = hdl_skip_group(t, i);
            else if (w == ";" && deep == 0 && !(i + 1 < stop && t[i + 1].text == "else")) return i + 1;
        }
        return stop;
    }

    // The same of all that is in it.
    const std::string& whole_why(const std::string& name) {
        if (const auto it = why.find(name); it != why.end()) return it->second;
        why[name] = {};  // (a module in itself: no reason of its own)
        std::string w = own_why(name);
        if (const auto it = ix.modules.find(name); w.empty() && it != ix.modules.end())
            for (const HdlInstance& in : it->second.instances) {
                if (!w.empty()) break;
                w = whole_why(in.module);
            }
        return why[name] = w;
    }

    // ------------------------------------------------ where the testbench meets the design

    // A port's declaration in its module: whether it is signed.
    bool signed_port(const Place& p, const std::string& port) const {
        const std::vector<Tok>& t = sources[p.source].t;
        for (size_t i = p.from; i < p.to; ++i) {
            if (t[i].text != port) continue;
            for (size_t k = i; k > p.from; --k) {
                const std::string& w = t[k - 1].text;
                if (w == "signed" || w == "int" || w == "integer" || w == "byte" || w == "shortint" || w == "longint") return true;
                if (w == "input" || w == "output" || w == ";") return false;
            }
        }
        return false;
    }

    std::string cut_at(const std::string& in, const HdlInstance& inst, CheckpointCut* c) {
        const Place& where = places.at(in);
        const Source& s = sources[where.source];
        const std::vector<Tok>& t = s.t;
        const HdlModule &outer = ix.modules.at(in), &m = ix.modules.at(inst.module);
        const std::string what = shown(s.of->path, inst.at.line);
        c->in = in, c->name = inst.name, c->module = inst.module, c->file = s.of->path;
        // Its words: module #(...) name ( ... ) ;
        size_t i = where.from;
        while (i < where.to && !(t[i].line == inst.start.line && t[i].col == inst.start.col)) ++i;
        if (i >= where.to || t[i].text != inst.module) return what + ": more than one instance in a statement";
        c->start = t[i].off;
        c->alone = t[i - 1].text == "else" || t[i - 1].text == ":" || (t[i - 1].text == ")" && t[i - 2].text != "*");
        if (++i < where.to && t[i].text == "#") {
            if (t[++i].text != "(") return what + ": its parameters are not in parentheses";
            i = hdl_skip_group(t, i) + 1;
        }
        if (i + 1 >= where.to || t[i].text != inst.name || inst.name.starts_with('\\')) return what + ": its name is not a plain one";
        if (t[++i].text != "(") return what + ": an array of instances";
        c->open = t[i].off;
        i = hdl_skip_group(t, i);
        c->close = t[i].end;
        if (i + 1 >= where.to || t[i + 1].text != ";") return what + ": more than one instance in a statement";
        c->end = t[i + 1].end;
        // Its ports.
        std::map<std::string, std::string> given;
        for (const HdlParamValue& v : hdl_param_values(m, &inst, values[in])) given[v.name] = v.value;
        const HdlExpr::Lookup value = lookup(m, given);
        const RtlModule* rtl = logic.contains(inst.module) ? logic.at(inst.module) : nullptr;
        std::map<std::string, std::string> connected;
        for (const auto& [port, conn] : hdl_connections(ix, inst)) connected[port] = conn.expr;
        bool inputs = false;
        for (const HdlPort& q : m.ports) {
            CheckpointPort p;
            p.name = q.name;
            if (q.dir != "input" && q.dir != "output") return what + ": its port " + q.name + (q.dir == "inout" ? " is an inout" : " is an interface");
            p.input = q.dir == "input";
            const auto it = connected.find(q.name);
            p.expr = it == connected.end() ? std::string() : std::string(str_trim(it->second));
            const std::vector<Tok> e = verilog_tokens(p.expr);
            p.cut = !p.expr.empty() && std::ranges::any_of(e, [](const Tok& x) { return x.ident; });
            if (!p.expr.empty() && !p.cut && !p.input) return what + ": its output " + q.name + " is connected to no signal";
            RtlWidth w;
            if (rtl)
                if (const auto d = rtl->widths.find(q.name); d != rtl->widths.end()) w = d->second;
            if (w.type.empty() && w.packed.empty() && w.fields.empty() && !q.range.empty()) w.packed = {q.range.substr(1, q.range.size() - 2)};
            if (w.type.empty() && w.fields.empty() && !q.type.empty()) w.type = q.type;
            const std::optional<RtlShape> shape = rtl_shape(w, types, value);
            if (p.cut && (!shape || !shape->array.empty() || (!shape->fields.empty() && !shape->side_by_side) || !shape->bits() || shape->bits() > 65536))
                return what + ": how many bits its port " + q.name + " has cannot be told";
            p.width = shape ? static_cast<u32>(shape->bits()) : 1;
            p.is_signed = signed_port(places.at(inst.module), q.name);
            inputs = inputs || (p.input && p.cut);
            // (A variable of an enum type is assigned as one.)
            if (const auto st = outer.signal_types.find(p.expr); !p.input && st != outer.signal_types.end() && (outer.enums.contains(st->second) || ix.enums.contains(st->second))) {
                p.cast = st->second;
                for (size_t k = where.from; k + 3 < where.to; ++k)
                    if (t[k].ident && t[k + 1].text == ":" && t[k + 2].text == ":" && t[k + 3].text == st->second) p.cast = t[k].text + "::" + st->second;
            }
            c->ports.push_back(std::move(p));
        }
        if (!inputs) return what + ": it has no input the testbench drives";
        return {};
    }

    void live(const std::string& name, const std::map<std::string, std::string>& given) {
        CheckpointModule& own = out.modules[name];
        if (own.live) {
            if (values[name] != given) values[name].clear();  // (made twice, with other parameters)
            return;
        }
        own.live = true;
        values[name] = given;
        const auto it = ix.modules.find(name);
        if (it == ix.modules.end()) return;
        for (const HdlInstance& in : it->second.instances) {
            if (!ix.modules.contains(in.module)) continue;
            std::string no = whole_why(in.module);
            CheckpointCut c;
            if (no.empty()) no = cut_at(name, in, &c);
            if (no.empty()) {
                out.cuts.push_back(std::move(c));
                continue;
            }
            if (out.why.empty()) out.why = no;
            std::map<std::string, std::string> next;
            for (const HdlParamValue& v : hdl_param_values(ix.modules.at(in.module), &in, given)) next[v.name] = v.value;
            live(in.module, next);
        }
    }

    void asleep(const std::string& name) {
        CheckpointModule& own = out.modules[name];
        if (own.asleep) return;
        own.asleep = true;
        if (const auto it = ix.modules.find(name); it != ix.modules.end())
            for (const HdlInstance& in : it->second.instances) asleep(in.module);
    }

    // What the testbench's part reads of the design's inside, which is not there while the design sleeps.
    void looks_inside() {
        std::set<std::string> names;
        for (const CheckpointCut& c : out.cuts) names.insert(c.name);
        std::string no;
        std::set<std::string> prints;
        for (const auto& [name, m] : out.modules) {
            if (!m.live || !places.contains(name)) continue;
            const Place& p = places.at(name);
            const std::vector<Tok>& t = sources[p.source].t;
            std::vector<std::string> calls;  // (the system call each ( is of)
            bool starts = true;              // (a statement does here)
            for (size_t i = p.from; i < p.to; ++i) {
                const std::string& w = t[i].text;
                if (w == "(") calls.push_back(t[i - 1].text);
                if (w == ")" && !calls.empty()) calls.pop_back();
                const bool here = std::exchange(starts, w == ";" || w == "begin" || w == "end" || w == "else" || w == ")" || (i && t[i - 1].text == "#") || w == "#" || (starts && (w == "." || t[i].ident)));
                if (!names.contains(w) || (t[i - 1].text == "." && (i < 2 || !t[i - 2].ident))) continue;
                size_t k = i + 1;
                if (k < p.to && t[k].text == "[") k = hdl_skip_group(t, k) + 1;
                if (k >= p.to || t[k].text != ".") continue;
                std::string call;
                for (const std::string& c : calls)
                    if (c.starts_with('$')) call = c;
                if (call.starts_with("$dump") || call.starts_with("$readmem")) continue;
                if (call == "$display" || call == "$write" || call == "$monitor" || call == "$strobe" || call.starts_with("$fdisplay") || call.starts_with("$fwrite")) {
                    prints.insert(at(p, i));
                    continue;
                }
                if (here && calls.empty()) {  // (dut.mem[0] = ...;)
                    while (k < p.to && (t[k].text == "." || t[k].ident || t[k].text == "[")) k = t[k].text == "[" ? hdl_skip_group(t, k) + 1 : k + 1;
                    if (k < p.to && (t[k].text == "=" || t[k].text == "<")) continue;
                }
                if (no.empty()) no = at(p, i) + " looks at " + w + "'s inside, which is not there until the design wakes";
            }
        }
        if (!no.empty()) out.cuts.clear(), out.why = no;
        for (const std::string& s : prints) out.cautions.push_back(s + " prints what is inside the design: before the checkpoint that is not what it was");
    }

    void instance(const std::string& in, const std::string& name, const std::string& module) {
        const auto [it, fresh] = out.instances.try_emplace(in + "." + name, module);
        if (!fresh && it->second != module) it->second.clear();
    }

    void bound() {
        for (const Source& s : sources)
            for (size_t i = 0; i + 2 < s.t.size(); ++i) {
                if (s.t[i].text != "bind" || !s.t[i + 1].ident) continue;
                size_t k = i + 2;
                while (k < s.t.size() && (s.t[k].text == "." || s.t[k].text == ":" || (s.t[k].ident && k + 1 < s.t.size() && (s.t[k + 1].text == "." || s.t[k + 1].text == ":")))) ++k;
                if (k >= s.t.size() || !s.t[k].ident) continue;
                const std::string& what = s.t[k].text;
                const std::string no = whole_why(what);
                if (k + 1 < s.t.size() && s.t[k + 1].ident) instance(s.t[i + 1].text, s.t[k + 1].text, what);
                if (no.empty()) asleep(what);
                else if (out.modules.contains(s.t[i + 1].text) && out.modules.at(s.t[i + 1].text).asleep) out.cuts.clear(), out.why = no;
            }
    }

    // ------------------------------------------------ what a module's variables are

    std::string start_of(const HdlModule& m, const RtlExpr& e) const {
        const std::string text = without_spaces(e.shown.empty() ? e.path : e.shown);
        if (text == "'0" || text == "0" || text == "'b0" || text == "'h0") return "0";
        if (text == "'1") return "1";
        std::optional<i64> v = rtl_number(text, types, lookup(m));
        if (!v)
            for (const std::map<std::string, u64>* names : {&out.modules.at(m.name).states, &out.states})
                if (const auto it = names->find(text); it != names->end() && !v) v = static_cast<i64>(it->second);
        if (!v && text.starts_with("{") && text.find_first_not_of("{}0123456789'bdhABCDEFWabcdef") == std::string::npos && text.find("1'b0") != std::string::npos) v = 0;  // ({W{1'b0}})
        if (!v) return {};
        if (*v == 0) return "0";
        std::string bits;
        for (u64 x = static_cast<u64>(*v); x; x >>= 1) bits.insert(bits.begin(), x & 1 ? '1' : '0');
        return "0" + bits;
    }

    void variables(CheckpointModule* own, const std::string& name) {
        const Place& p = places.at(name);
        const Source& s = sources[p.source];
        const HdlModule& m = ix.modules.at(name);
        for (const auto& [type, names] : m.enums)
            for (const auto& [v, n] : names) own->states[n] = v;
        for (const auto& [signal, names] : m.case_names)
            for (const auto& [v, n] : names) own->states[n] = v;
        for (const HdlParam& q : m.params) own->params.push_back(q.name + "=" + without_spaces(q.value));
        for (const VerilogInclude& i : s.includes) own->opaque |= i.at > s.t[p.from].off && i.at < s.t[p.to - 1].end;
        const std::string_view all = std::string_view(s.active).substr(s.t[p.from].off, s.t[p.to - 1].end - s.t[p.from].off);
        for (size_t at = all.find('`'); at != std::string_view::npos; at = all.find('`', at + 1)) {  // (a macro that is a number says nothing of variables)
            size_t e = at + 1;
            while (e < all.size() && word_char(all[e])) ++e;
            const auto d = out.defines.find(all.substr(at + 1, e - at - 1));
            own->opaque |= d == out.defines.end() || d->second.find_first_of(";(=") != std::string::npos;
        }
        for (size_t i = p.from; i < p.to; ++i) {
            if (s.t[i].text == "initial") own->initials.push_back(words_with_strings(s, i, statement_end(s.t, i + 1, p.to)));
            if (s.t[i].text == "$past" || s.t[i].text == "$rose" || s.t[i].text == "$fell" || s.t[i].text == "$stable" || s.t[i].text == "$changed" ||
                (s.t[i].text == "#" && i + 1 < p.to && s.t[i + 1].text == "#") || (s.t[i].text == "|" && i + 2 < p.to && s.t[i + 1].text == "=" && s.t[i + 2].text == ">"))
                own->looks_back.push_back(at(p, i));
        }
        const auto found = logic.find(name);
        if (found == logic.end()) return;
        const RtlModule& rtl = *found->second;
        const Text text{&s.t, p.from, p.to};
        std::map<std::string, u8> how;  // (1: at an edge; 2: worked out; 4: a latch)
        for (const auto& [n, wide] : rtl.signals) {
            CheckpointVar& v = own->vars[n];
            if (const auto w = rtl.widths.find(n); w != rtl.widths.end()) v.width = width_text(w->second);
            if (rtl.inputs.contains(n)) how[n] |= 2;
        }
        for (const RtlAssign& a : rtl.assigns) {
            const std::string value = "assign " + text(a.target.line, a.target.col) + ";";
            auto one = [&](const RtlExpr& t) { how[root_name(t.path)] |= 2, own->vars[root_name(t.path)].drivers += value; };
            if (a.target.op == RtlExpr::Op::kJoin) std::ranges::for_each(a.target.kids, one);
            else one(a.target);
        }
        for (const HdlInstance& in : m.instances) {
            const auto child = ix.modules.find(in.module);
            for (const auto& [port, conn] : hdl_connections(ix, in)) {
                bool output = false;
                if (child != ix.modules.end())
                    for (const HdlPort& q : child->second.ports) output |= q.name == port && q.dir == "output";
                if (!output) continue;
                const std::vector<Tok> e = verilog_tokens(conn.expr);
                for (size_t k = 0; k < e.size(); ++k) {
                    if (e[k].text == "[") k = hdl_skip_group(e, k);
                    else if (e[k].ident && (k == 0 || e[k - 1].text != ".")) how[e[k].text] |= 2, own->vars[e[k].text].drivers += in.module + " " + in.name + "." + port + ";";
                }
            }
        }
        for (const RtlProcess& q : rtl.processes) {
            const bool edge = std::ranges::any_of(q.events, [](const RtlEvent& e) { return e.edge != RtlEvent::Edge::kNone; });
            std::string value;
            for (const RtlEvent& e : q.events) value += (e.edge == RtlEvent::Edge::kRising ? "+" : e.edge == RtlEvent::Edge::kFalling ? "-" : "~") + e.on.path + e.on.part + ",";
            value += ":";
            std::set<std::string> given;
            each_target(q.body, [&](const RtlExpr& t, const RtlStmt&) { given.insert(root_name(t.path)); });
            std::map<std::string, std::string> each;
            given_by(q.body, text, {}, &each);
            for (const std::string& n : given) {
                if (!own->vars.contains(n)) continue;
                how[n] = static_cast<u8>(how[n] | (edge ? 1 : always_given(q.body, n) ? 2 : 4));
                own->vars[n].drivers += value + each[n];
            }
            if (!edge) continue;
            // What its reset gives.
            std::vector<const std::vector<RtlStmt>*> resets;
            if (const std::optional<RtlClocked> c = rtl_clocked(q)) resets = c->in_reset;
            if (resets.empty())
                for (const RtlStmt& st : q.body)
                    if (st.kind == RtlStmt::Kind::kIf && !st.arms.empty() && st.arms[0].when.size() == 1 && reset_name(only_signal(st.arms[0].when[0]))) resets.push_back(&st.arms[0].body);
            for (const std::vector<RtlStmt>* b : resets)
                each_target(*b, [&](const RtlExpr& t, const RtlStmt& st) {
                    const std::string n = root_name(t.path);
                    if (!own->vars.contains(n)) return;
                    CheckpointVar& v = own->vars[n];
                    v.reset += text(st.line, st.col) + ";";
                    if (st.reads.size() == 1 && t.path == n && t.part.empty()) v.start = start_of(m, st.reads[0]);
                });
        }
        for (const auto& [n, value] : rtl.starts)
            if (const auto v = own->vars.find(n); v != own->vars.end()) {
                v->second.reset += "=" + text(value.line, value.col) + ";";
                if (v->second.start.empty()) v->second.start = start_of(m, value);
            }
        for (auto& [n, v] : own->vars) {
            const u8 h = how[n];
            v.kind = h == 1 ? CheckpointVar::kState : h == 2 ? CheckpointVar::kDerived : CheckpointVar::kPlain;
            v.latch = h & 4;
        }
    }

    // ------------------------------------------------ all of it

    void read(const CheckpointSources& given, const std::string& top, Defines defines) {
        out.sources = given;
        sources.resize(given.size());
        std::vector<HdlFileIndex> indexes(given.size());
        std::vector<const HdlFileIndex*> all;
        for (size_t i = 0; i < given.size(); ++i) {
            Source& s = sources[i];
            s.of = &out.sources[i];
            if (s.of->kind == CheckpointSource::kData || vhdl_source_name(s.of->path)) continue;
            // (An included file's defines are its includer's from there on; the files come in the list's order, so its own are read first.)
            if (s.of->kind == CheckpointSource::kFile)
                for (const std::string& name : quoted_after(s.of->text, "`include"))
                    for (const CheckpointSource& x : out.sources)
                        if (x.kind == CheckpointSource::kIncluded && (x.path == name || x.path.ends_with("/" + name))) (void)verilog_active(x.text, &defines);
            s.active = verilog_active(s.of->text, &defines, &s.includes);
            s.t = verilog_tokens(s.active);
            s.rtl = rtl_read_verilog(s.active);
            indexes[i] = hdl_index_file(s.of->path, s.active);
            all.push_back(&indexes[i]);
        }
        out.defines = defines;
        ix = hdl_index_merge(all);
        std::vector<const RtlFile*> files;
        for (size_t i = 0; i < sources.size(); ++i) {
            const Source& s = sources[i];
            files.push_back(&s.rtl);
            for (const auto& [n, w] : s.rtl.types) types.emplace(n, w);
            for (const RtlModule& m : s.rtl.modules) logic.try_emplace(m.name, &m);
            std::string& outside = out.outside[s.of->path];
            size_t last = 0;
            for (size_t k = 0; k + 1 < s.t.size(); ++k) {
                const std::string& w = s.t[k].text;
                if (w != "module" && w != "macromodule" && w != "interface" && w != "program") continue;
                if (k && (s.t[k - 1].text == "virtual" || s.t[k - 1].text == "extern")) continue;
                size_t n = k + 1;
                while (n < s.t.size() && (s.t[n].text == "automatic" || s.t[n].text == "static")) ++n;
                const std::string close = "end" + (w == "macromodule" ? std::string("module") : w);
                size_t e = n;
                while (e < s.t.size() && s.t[e].text != close) ++e;
                if (n >= s.t.size() || e >= s.t.size()) break;
                outside += words_with_strings(s, last, k);
                last = e + 1;
                if (places.try_emplace(s.t[n].text, Place{i, k, e + 1}).second) {
                    CheckpointModule& m = out.modules[s.t[n].text];
                    m.name = s.t[n].text, m.file = s.of->path, m.line = s.t[k].line;
                    m.text = words_with_strings(s, k, e + 1);
                }
                k = e;
            }
            outside += words_with_strings(s, last, s.t.size());
        }
        out.constants = rtl_constants(files);
        for (const auto& [type, names] : ix.enums)
            for (const auto& [v, n] : names) out.states[n] = v;
        out.top = top;
        if (out.top.empty()) {  // (the testbench: made by no other, and it runs by itself)
            std::vector<std::string> tops;
            for (const std::string& n : ix.tops)
                if (places.contains(n) && !own_why(n).empty()) tops.push_back(n);
            if (tops.size() == 1) out.top = tops[0];
        }
        if (out.top.empty() || !places.contains(out.top)) {
            out.why = out.top.empty() ? "which module is the testbench cannot be told: say it as the configuration's \"top\"" : "no module " + out.top + " in the sources";
            return;
        }
        live(out.top, {});
        for (const CheckpointCut& c : out.cuts) asleep(c.module);
        looks_inside();
        bound();
        if (out.cuts.empty() && out.why.empty()) out.why = out.top + " has no design in it: no instance of a module";
        if (!out.cuts.empty()) out.why.clear();
        for (auto& [name, m] : out.modules) {
            if (!places.contains(name) || !ix.modules.contains(name)) continue;
            variables(&m, name);
            for (const HdlInstance& in : ix.modules.at(name).instances) instance(name, in.name, in.module);
            if (m.asleep && !out.cuts.empty() && !m.looks_back.empty())
                out.cautions.push_back(m.looks_back[0] + " is an assertion on earlier cycles: it sees none from before the checkpoint");
        }
        for (const Source& s : sources) {
            bool any_live = s.of->path == out.modules.at(out.top).file;
            for (const auto& [name, p] : places) any_live |= out.modules.at(name).live && sources[p.source].of == s.of;
            for (const VerilogInclude& i : s.includes)
                for (const CheckpointSource& x : out.sources)
                    if (x.kind == CheckpointSource::kIncluded && (x.path == i.name || x.path.ends_with("/" + i.name))) out.live_files[x.path] |= any_live;
        }
    }
};

}  // namespace

CheckpointDesign checkpoint_design(const CheckpointSources& sources, const std::string& top, Defines defines) {
    Reading r;
    r.read(sources, top, std::move(defines));
    return std::move(r.out);
}

// ---------------------------------------------------------------- what has changed

namespace {

bool has_word(std::string_view words, std::string_view w) {
    for (size_t at = words.find(w); at != std::string_view::npos; at = words.find(w, at + 1))
        if ((at == 0 || !word_char(words[at - 1])) && (at + w.size() >= words.size() || !word_char(words[at + w.size()]))) return true;
    return false;
}

// A name whose value is another now ("": none).
std::string moved(const std::map<std::string, u64>& was, const std::map<std::string, u64>& now) {
    for (const auto& [n, v] : was)
        if (const auto it = now.find(n); it != now.end() && it->second != v) return n;
    return {};
}

}  // namespace

CheckpointChange checkpoint_change(const CheckpointDesign& was, const CheckpointDesign& now, const std::string& root) {
    CheckpointChange out;
    auto shown = [&](const std::string& path) { return path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; };
    auto unsafe = [&](std::string why) {
        if (out.unsafe.empty()) out.unsafe = std::move(why);
    };
    if (now.cuts.empty()) unsafe(now.why);
    if (was.cuts.empty()) unsafe(was.why);
    // What is read, other than Verilog.
    std::map<std::string, const CheckpointSource*> before;
    for (const CheckpointSource& s : was.sources) before[s.path] = &s;
    for (const CheckpointSource& s : now.sources) {
        const auto it = before.find(s.path);
        if (it != before.end() && it->second->text == s.text) continue;
        if (s.kind == CheckpointSource::kData) out.any = true, unsafe(shown(s.path) + ", which a memory is filled from, has changed");
        else if (vhdl_source_name(s.path)) out.any = true, unsafe(shown(s.path) + " is VHDL, which blit does not read here, and has changed");
        else if (s.kind == CheckpointSource::kIncluded && it != before.end()) {
            if (const auto l = now.live_files.find(s.path); l != now.live_files.end() && l->second) out.any = true, unsafe(shown(s.path) + ", which the testbench includes, has changed");
        }
    }
    // The testbench's part, by module; and what is outside them all.
    std::string live;
    for (const auto& [name, m] : now.modules) {
        if (m.live) live += m.text;
        const auto it = was.modules.find(name);
        if (it == was.modules.end()) {
            if (m.live && !m.text.empty()) out.any = true, unsafe("the testbench has a new part, " + name);
            continue;
        }
        if ((m.live || it->second.live) && m.text != it->second.text) out.any = true, unsafe("the testbench has changed: " + name + (m.file.empty() ? "" : " (" + shown(m.file) + ")"));
    }
    for (const auto& [name, value] : now.defines) {
        const auto it = was.defines.find(name);
        if (it != was.defines.end() && it->second == value) continue;
        if (has_word(live, name)) out.any = true, unsafe("the testbench uses `" + name + ", which has changed");
        else if (it != was.defines.end()) out.any = true, out.changed.push_back("`" + name);
    }
    for (const auto& [name, value] : was.constants) {
        const auto it = now.constants.find(name);
        if (it != now.constants.end() && it->second == value) continue;
        out.any = true;
        if (has_word(live, name)) unsafe("the testbench uses " + name + ", which has changed");
        out.changed.push_back(name + " = " + (it == now.constants.end() ? std::string("gone") : std::to_string(it->second)));
    }
    if (const std::string n = moved(was.states, now.states); !n.empty()) out.any = true, unsafe("the state " + n + " is another number now, so a saved one would mean another state");
    for (const auto& [path, words] : now.outside) {
        const auto it = was.outside.find(path);
        if (it == was.outside.end() || it->second == words) continue;
        out.any = true;
        const auto l = now.live_files.find(path);
        if (words.find("class ") != std::string::npos || words.find("bind ") != std::string::npos || (l != now.live_files.end() && l->second)) unsafe("what " + shown(path) + " has outside its modules has changed");
    }
    // Where they meet.
    auto met = [](const CheckpointDesign& d) {
        std::string s;
        for (const CheckpointCut& c : d.cuts) {
            s += c.in + "." + c.name + ":" + c.module + "(";
            for (const CheckpointPort& p : c.ports) s += p.name + (p.input ? "<" : ">") + std::to_string(p.width) + (p.cut ? "" : "-") + ",";
            s += ")";
        }
        return s;
    };
    if (!now.cuts.empty() && !was.cuts.empty() && met(was) != met(now)) out.any = true, unsafe("the design's ports have changed");
    // The design.
    for (const auto& [name, m] : now.modules) {
        if (!m.asleep) continue;
        const auto it = was.modules.find(name);
        if (it == was.modules.end() || !it->second.asleep) {
            out.any = true;
            out.changed.push_back(name + (m.file.empty() ? "" : " (" + shown(m.file) + ")") + ": new");
            for (const auto& [n, v] : m.vars)
                if (v.kind == CheckpointVar::kState) out.added.push_back(name + "." + n);
            continue;
        }
        const CheckpointModule& w = it->second;
        if (w.text == m.text && w.states == m.states) continue;
        out.any = true;
        if (const std::string n = moved(w.states, m.states); !n.empty()) unsafe("the state " + n + " of " + name + " is another number now, so a saved one would mean another state");
        std::string vars;
        for (const auto& [n, v] : m.vars) {
            const auto o = w.vars.find(n);
            if (o == w.vars.end()) {
                if (v.kind != CheckpointVar::kDerived) out.added.push_back(name + "." + n);
                vars += (vars.empty() ? "" : ", ") + n;
                continue;
            }
            const CheckpointVar& x = o->second;
            if (v.kind != CheckpointVar::kDerived && x.kind != CheckpointVar::kDerived) {
                if (v.width != x.width) unsafe(name + "." + n + " is " + (v.width.empty() ? "one bit" : v.width) + " now, and was " + (x.width.empty() ? "one bit" : x.width));
                if (v.reset != x.reset) unsafe(name + "." + n + " starts with another value now, and what it is at the checkpoint came of the old one");
                if ((v.latch || x.latch) && v.drivers != x.drivers) unsafe("the latch " + name + "." + n + " is made another way now");
            }
            if (v.kind != CheckpointVar::kDerived && x.kind == CheckpointVar::kDerived) out.added.push_back(name + "." + n);
            if (v.drivers != x.drivers) vars += (vars.empty() ? "" : ", ") + n;
        }
        // (An initial block has run by the checkpoint: another one would have left other values, but in what is new.)
        for (const std::string& i : m.initials) {
            if (std::ranges::find(w.initials, i) != w.initials.end()) continue;
            bool only_new = true;
            for (const auto& [n, v] : w.vars) only_new = only_new && !has_word(i, n);
            if (!only_new) unsafe("an initial block of " + name + " has changed");
        }
        for (const std::string& i : w.initials)
            if (std::ranges::find(m.initials, i) == m.initials.end() && std::ranges::none_of(m.initials, [&](const std::string&) { return false; }) && m.initials.size() < w.initials.size())
                unsafe("an initial block of " + name + " is gone");
        out.changed.push_back(name + " (" + shown(m.file) + ")" + (vars.empty() ? "" : ": " + vars));
    }
    return out;
}

}  // namespace blit
