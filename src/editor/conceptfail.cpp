#include "conceptfail.hpp"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <memory>
#include <utility>

#include "cxxshape.hpp"
#include "cxxtext.hpp"
#include "strutil.hpp"
#include "syntaxtree.hpp"

namespace blit {
namespace {

constexpr u32 kNone = SourceCode::kNone;
constexpr size_t kMostParts = 20'000;  // (of one error's: an overload set of hundreds, each with a tree)
constexpr int kDeepest = 100;          // (brackets inside one another, in a definition)

bool any_of(std::string_view w, std::initializer_list<std::string_view> list) { return std::ranges::find(list, w) != list.end(); }

// ---------------------------------------------------------------- the output, a line at a time

struct Line {
    ConceptPlace place;
    std::string text;      // with no path, no "note:" and no bullet
    bool error = false, note = false, bullet = false;
    size_t indent = 0;
};

// "sum.cpp:12:5:" at the start of a line: its length.
size_t place_length(std::string_view l, ConceptPlace* p) {
    for (size_t colon = l.find(':'); colon != std::string_view::npos; colon = l.find(':', colon + 1)) {
        size_t i = colon + 1;
        u32 v[2] = {0, 0};
        int n = 0;
        for (; n < 2; ++n) {
            const size_t from = i;
            for (; i < l.size() && i < from + 9 && l[i] >= '0' && l[i] <= '9'; ++i) v[n] = v[n] * 10 + static_cast<u32>(l[i] - '0');
            if (i == from || i >= l.size() || l[i] != ':') break;
            ++i;
        }
        if (n < 2) continue;
        *p = {std::string(l.substr(0, colon)), v[0], v[1]};
        return i;
    }
    return 0;
}

std::string plain_quotes(std::string_view s) {  // (GCC's are ‘ and ’ in a UTF-8 locale)
    std::string out;
    for (size_t i = 0; i < s.size(); ++i)
        if (s.compare(i, 3, "\xE2\x80\x98") == 0 || s.compare(i, 3, "\xE2\x80\x99") == 0) out += '\'', i += 2;
        else out += s[i];
    return out;
}

std::vector<Line> lines_of(std::string_view output) {
    std::vector<Line> out;
    for (size_t at = 0; at < output.size();) {
        const size_t nl = std::min(output.find('\n', at), output.size());
        std::string l = plain_quotes(output.substr(at, nl - at));
        at = nl + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        Line x;
        x.indent = std::min(l.find_first_not_of(' '), l.size());
        std::string_view s = std::string_view(l).substr(x.indent);
        if (s.empty()) continue;
        for (const std::string_view b : {"\xE2\x80\xA2 ", "* "})
            if (x.indent >= 2 && s.starts_with(b)) x.bullet = true, s.remove_prefix(b.size());
        const size_t place = place_length(s, &x.place);
        // (A line of the source it quotes: "   14 | ...", and the marks under it.)
        if (!place && !x.bullet && x.indent) continue;
        s = str_trim(s.substr(place));
        for (const std::string_view kind : {"fatal error: ", "error: ", "note: "})
            if (s.starts_with(kind)) {
                (kind == "note: " ? x.note : x.error) = true;
                s = str_trim(s.substr(kind.size()));
                break;
            }
        if (s.empty() && !out.empty() && place && x.indent && !x.bullet) {  // (the place of the bullet above)
            if (out.back().place.path.empty()) out.back().place = std::move(x.place);
            continue;
        }
        x.text = std::string(s);
        out.push_back(std::move(x));
    }
    return out;
}

// ---------------------------------------------------------------- what is said, in order

struct Said {
    enum Kind : u8 { kTemplate, kInside, kReason } kind = kReason;
    ConceptPlace place;
    std::string text, why;
    bool whole = false;  // of a requirement, where its place is that of its first part
};
struct Error {
    ConceptFailure f;
    std::vector<Said> said;
    bool stops = false;  // it says one requirement that failed, not each (Clang)
};

// "'x' [with T = int; U = char]": what is after "with ", its ; made commas.
std::string with_of(std::string_view s) {
    const size_t at = s.rfind("[with "), end = s.rfind(']');
    if (at == std::string_view::npos || end == std::string_view::npos || end < at) return {};
    std::string w(s.substr(at + 6, end - at - 6));
    for (size_t i = 0; (i = w.find("; ", i)) != std::string::npos;) w.replace(i, 1, ",");
    return "with " + short_type_names(w);
}

std::vector<Error> errors_of(std::string_view output) {
    std::vector<Error> out;
    std::vector<Said> chain;  // (GCC's "required for the satisfaction of", the innermost first)
    bool explains = false;    // (the last reason ended with "because": the next error says why)
    auto flush = [&](Error& e) {
        for (; !chain.empty(); chain.pop_back()) e.said.push_back(std::move(chain.back()));
    };
    const std::vector<Line> lines = lines_of(output);
    for (const Line& l : lines) {
        const std::string_view s = l.text;
        const bool deduced = s.starts_with("deduced expression type does not satisfy");
        if (l.error && !out.empty() && (explains || deduced)) {
            if (!out.back().said.empty() && out.back().said.back().why.empty()) out.back().said.back().why = deduced ? std::string("what it gives does not satisfy it") : std::string(s);
            explains = false;
            continue;
        }
        if (l.error && !l.bullet) {
            chain.clear();
            out.push_back({});
            out.back().f.place = l.place;
            out.back().f.message = short_type_names(l.text);
        }
        if (out.empty()) continue;
        Error& e = out.back();
        explains = false;
        if (s.starts_with("because ") || (s.starts_with("and ") && l.note)) {
            // Clang: because 'const char *' does not satisfy 'Number'.
            e.stops = true;
            std::string why = short_type_names(s.substr(s.find(' ') + 1));
            if (why.ends_with(':')) why.pop_back();
            e.said.push_back({Said::kReason, l.place, {}, std::move(why)});
        } else if (s.starts_with("required for the satisfaction of ")) {
            const size_t a = s.find('\''), b = s.find("' [with", a + 1);
            chain.push_back({Said::kInside, l.place, a == std::string_view::npos ? std::string() : std::string(s.substr(a + 1, std::min(b, s.rfind('\'')) - a - 1)), with_of(s)});
        } else if (s.starts_with("In substitution of ") || s.contains(": In substitution of ") || s.starts_with("in requirements with ")) {
            continue;
        } else if (s.starts_with("required by the constraints of ")) {
            // GCC, of a concept that was asked for by itself, or of a class's template.
            const size_t a = s.find('\''), b = s.rfind('\''), c = s.rfind("concept ", b);
            if (a == std::string_view::npos || b <= a) continue;
            if (c != std::string_view::npos && c > a) e.said.push_back({Said::kInside, l.place, std::string(s.substr(c + 8, b - c - 8)), {}});
            else if (std::ranges::none_of(e.said, [](const Said& x) { return x.kind == Said::kTemplate; })) e.said.push_back({Said::kTemplate, l.place, {}, {}});
        } else if (s.starts_with("required from ") || s.starts_with("required by ") || s.contains("requested here")) {
            if (!l.place.path.empty()) e.f.through.push_back(l.place);
        } else if (s.starts_with("candidate") && s.contains("constraints not satisfied")) {
            e.said.push_back({Said::kTemplate, l.place, {}, with_of(s)});  // Clang: candidate template ignored: constraints not satisfied [with T = int]
        } else if (s.starts_with("candidate") && s.contains(": '")) {
            // GCC: candidate: 'template<class T> ... draw(const T&)', and only then why not.
            chain.clear();
            const size_t a = s.find('\'');
            e.said.push_back({Said::kTemplate, l.place, short_type_names(s.substr(a + 1, s.rfind('\'') - a - 1)), {}});
        } else if (s.starts_with("the expression ") || s.starts_with("the required ") || s.starts_with("no operand of the disjunction") || s.starts_with("the operand ") || s.starts_with("nested requirement") ||
                   s.contains("does not satisfy return-type-requirement") || s.contains("is not satisfied") || s.contains("is unsatisfied") || s.contains("is not 'noexcept'")) {
            flush(e);
            Said r{Said::kReason, l.place, {}, {}, s.starts_with("nested requirement")};
            explains = s.ends_with("because");
            if (s.contains("evaluated to 'false'")) r.why = "false" + (with_of(s).empty() ? std::string() : ", " + with_of(s));
            else if (!explains && !s.starts_with("no operand")) r.why = short_type_names(s);
            e.said.push_back(std::move(r));
        }
        if (const size_t q = s.find("constraint failure for '"); l.error && q != std::string_view::npos)  // (GCC, of a class)
            e.said.push_back({Said::kTemplate, l.place, short_type_names(s.substr(q + 24, s.rfind('\'') - q - 24)), {}});
        if (l.error && s.starts_with("constraints not satisfied for ")) e.said.push_back({Said::kTemplate, {}, {}, with_of(s)});  // (Clang, of a class)
    }
    return out;
}

// ---------------------------------------------------------------- a definition's parts

struct File {
    std::string text;
    SourceCode code;
    CxxShape shape;
    explicit File(std::string t) : text(std::move(t)), code(text), shape(code) {}
    File(const File&) = delete;
};

// A constraint as the source has it.
struct Expr {
    enum Kind : u8 { kAll, kAny, kAtom, kRequires } kind = kAtom;
    u32 from = 0, to = 0;  // tokens, past its last
    std::vector<Expr> kids;
};

class Constraint {
public:
    Constraint(const File& f, u32 end) : code_(f.code), shape_(f.shape), end_(end) {}
    // A || B, in a concept (`whole`: up to its ;) or in a requires-clause (ending with its last part).
    Expr any(u32& t, bool whole, int deep = 0) { return joined(t, whole, deep, "||", "or", Expr::kAny); }

private:
    Expr joined(u32& t, bool whole, int deep, std::string_view sign, std::string_view word, Expr::Kind kind) {
        Expr e;
        e.kind = kind, e.from = t;
        for (;;) {
            e.kids.push_back(kind == Expr::kAny ? joined(t, whole, deep, "&&", "and", Expr::kAll) : one(t, whole, deep));
            if (t >= end_ || (code_.word(t) != sign && code_.word(t) != word)) break;
            t = shape_.next(t);
        }
        e.to = t;
        if (e.kids.size() == 1) return Expr(std::move(e.kids[0]));
        return e;
    }
    Expr one(u32& t, bool whole, int deep) {
        const u32 from = t;
        if (code_.word(t) == "(" && closes(t) && deep < kDeepest) {
            // (Brackets around a part, where nothing more follows them.)
            const u32 close = code_.tokens()[t].match, after = shape_.next(close);
            if (!folds(t, close) && (!whole || after >= end_ || any_of(code_.word(after), {"&&", "||", "and", "or", ";", ")"}))) {
                u32 in = shape_.next(t);
                Constraint inner(code_, shape_, close);
                Expr e = inner.any(in, true, deep + 1);
                t = after;
                return e;
            }
        }
        if (code_.word(t) == "requires") {
            u32 k = shape_.next(t);
            if (code_.word(k) == "(" && closes(k)) k = shape_.next(code_.tokens()[k].match);
            if (code_.word(k) == "{" && closes(k)) {
                const u32 close = code_.tokens()[k].match;
                Expr e;
                e.kind = Expr::kRequires, e.from = from;
                for (u32 r = shape_.next(k); r < close;) {
                    Expr q;
                    q.from = r;
                    while (r < close && code_.word(r) != ";") r = shape_.next(closes(r) ? code_.tokens()[r].match : r);
                    q.to = r;
                    // (requires A<T> && B<T>; in one: its own parts.)
                    if (code_.word(q.from) == "requires" && deep < kDeepest) {
                        u32 in = shape_.next(q.from);
                        Expr of = Constraint(code_, shape_, r).any(in, true, deep + 1);
                        if (of.kind != Expr::kAtom) q.kids.push_back(std::move(of));
                    }
                    if (q.to > q.from) e.kids.push_back(std::move(q));
                    r = shape_.next(r);
                }
                e.to = t = shape_.next(close);
                return e;
            }
        }
        Expr e;
        e.from = from;
        for (bool first = true; t < end_; first = false) {
            const std::string_view w = code_.word(t);
            if (any_of(w, {"&&", "||", "and", "or", ";", ")", "}"})) break;
            // (A clause's part is a name with its arguments: what comes after that is the declaration.)
            if (!whole && !first && !any_of(w, {"::", "<", "."}) && !any_of(code_.word(last_), {"::", ".", "!"})) break;
            if (w == "<")
                if (const u32 past = angles(t); past != kNone) {
                    last_ = past - 1;
                    t = past;
                    continue;
                }
            last_ = t;
            t = shape_.next(closes(t) ? code_.tokens()[t].match : t);
        }
        if (t == from) t = shape_.next(t);  // (nothing there: not again)
        e.to = t;
        return e;
    }
    Constraint(const SourceCode& code, const CxxShape& shape, u32 end) : code_(code), shape_(shape), end_(end) {}
    bool folds(u32 open, u32 close) const {  // (A<Ts> && ...): one part, however many it stands for
        for (u32 t = shape_.next(open); t < close; t = shape_.next(closes(t) ? code_.tokens()[t].match : t))
            if (code_.word(t) == "..." && (shape_.next(t) == close || shape_.next(open) == t || any_of(code_.word(shape_.next(t)), {"&&", "||", "and", "or"}))) return true;
        return false;
    }
    bool closes(u32 t) const { return t < code_.tokens().size() && code_.tokens()[t].match != kNone && code_.tokens()[t].match > t; }
    // Past template arguments (kNone: a < that opens none).
    u32 angles(u32 t) const {
        int depth = 0;
        for (; t < end_; t = shape_.next(t)) {
            const std::string_view w = code_.word(t);
            if (w == "<") ++depth;
            else if (w == ">") --depth;
            else if (w == ">>") depth -= 2;
            else if (any_of(w, {";", "&&", "||"})) return kNone;
            else if (closes(t)) t = code_.tokens()[t].match;
            if (depth <= 0) return shape_.next(t);
        }
        return kNone;
    }
    const SourceCode& code_;
    const CxxShape& shape_;
    u32 end_, last_ = kNone;
};

// ---------------------------------------------------------------- the tree

class Tree {
public:
    using Source = std::function<std::string(const std::string&)>;
    Tree(const Source& source, std::map<std::string, std::unique_ptr<File>>& files) : source_(source), files_(files) {}

    std::vector<ConceptPart> make(const Error& e) {
        stops_ = e.stops;
        for (const Said& s : e.said) {
            if (nodes_.size() > kMostParts) break;
            if (s.kind == Said::kTemplate) begin(s, e);
            else if (s.kind == Said::kInside) enter(s, e);
            else reason(s, e);
        }
        std::vector<ConceptPart> out;
        for (const u32 top : tops_) {
            if (nodes_[top].kids.empty()) continue;  // (one that could not be used for another reason)
            settle(top);
            write(top, 0, &out);
        }
        return out;
    }

private:
    struct Node {
        ConceptPart part;
        std::vector<u32> kids;
        u32 under = kNone;
        const File* file = nullptr;  // where it is in the source, in tokens
        u32 from = kNone, to = kNone;
        Expr::Kind kind = Expr::kAtom;
        bool said = false;           // something the compiler said is of it, or of a part of it
    };
    // A definition whose parts are being told of.
    struct Open {
        const File* file = nullptr;
        u32 def = kNone;      // its first token
        u32 owner = 0, last = kNone;  // the node its parts are under, and the one told of last
    };

    const File* file(const std::string& path) {
        if (path.empty()) return nullptr;
        auto& f = files_[path];
        if (!f) f = std::make_unique<File>(source_(path));
        return f.get();
    }
    struct Where {
        const File* file = nullptr;
        u32 token = kNone, def = kNone;
    };
    Where where(const ConceptPlace& p) {
        Where w;
        w.file = file(p.path);
        const u32 at = w.file ? w.file->code.offset(p.line, p.col) : kNone;
        if (at == kNone) return w;
        w.token = std::min(w.file->code.token_from(at), static_cast<u32>(w.file->code.tokens().size()));
        if (w.token >= w.file->code.tokens().size()) return w.token = kNone, w;
        w.def = w.file->shape.declaration_at(w.token);
        return w;
    }
    std::string text(const File& f, u32 from, u32 to) const {  // (its words, however the source has them on lines)
        const std::vector<SourceCode::Token>& tokens = f.code.tokens();
        if (from >= to || to > tokens.size()) return {};
        std::string out;
        for (const char c : f.text.substr(tokens[from].at, tokens[to - 1].to - tokens[from].at))
            if (c != '\n' && c != '\t' && c != '\r' && c != ' ') out += c;
            else if (!out.ends_with(' ')) out += ' ';
        if (out.size() > 160) out.resize(157), out += "...";
        return out;
    }

    u32 add(u32 under, Node n) {
        nodes_.push_back(std::move(n));
        const u32 i = static_cast<u32>(nodes_.size()) - 1;
        if (nodes_[i].under = under; under != kNone) nodes_[under].kids.push_back(i);
        return i;
    }
    void begin(const Said& s, const Error& e) {
        open_.clear();
        const Where w = where(s.place);
        Node n;
        n.part.why = s.why;
        n.part.place = s.place;
        const bool quoted = !s.text.empty() && s.place == e.f.place;  // (the error's place, not the template's)
        n.part.text = w.def != kNone && !quoted ? header(*w.file, w.def, w.token) : s.text;
        n.file = w.file;
        tops_.push_back(add(kNone, std::move(n)));
        open_.push_back({quoted ? nullptr : w.file, quoted ? kNone : w.def, tops_.back(), kNone});
    }
    // "template <Shape T> void draw(const T&)": a declaration, up to its body.
    std::string header(const File& f, u32 def, u32 at) const {
        const auto& tokens = f.code.tokens();
        u32 from = def, to = at;
        // (A member's: from its own `template`, or its line.)
        for (u32 t = at; t-- > def;) {
            if (tokens[t].match != kNone && tokens[t].match < t && f.code.word(t) != "}") {
                t = tokens[t].match;
                continue;
            }
            if (any_of(f.code.word(t), {"{", "}", ";"}) || (f.code.word(t) == ":" && t > def && any_of(f.code.word(t - 1), {"public", "private", "protected"}))) {
                from = t + 1;
                break;
            }
        }
        while (to < tokens.size() && !any_of(f.code.word(to), {"{", ";"})) to = tokens[to].match != kNone && tokens[to].match > to ? tokens[to].match + 1 : to + 1;
        return text(f, from, to);
    }

    // The error itself as what the notes are of, where none said a template's place.
    void ready(const Error& e) {
        if (!open_.empty()) return;
        Node n;
        n.part.text = e.f.message;
        n.part.place = e.f.place;
        tops_.push_back(add(kNone, std::move(n)));
        open_.push_back({nullptr, kNone, tops_.back(), kNone});
    }
    // A definition's parts put under the part that names it.
    void into(const Where& w) {
        Open& top = open_.back();
        if (top.def == kNone && top.last == kNone) {  // (a class's template: known by its first reason's place)
            top.file = w.file, top.def = w.def;
            Node& n = nodes_[top.owner];
            if (n.part.text.empty()) n.part.text = header(*w.file, w.def, w.token), n.part.place = place(*w.file, w.def);
            return;
        }
        const u32 owner = top.last == kNone ? top.owner : top.last;
        open_.push_back({w.file, w.def, owner, kNone});
    }
    static ConceptPlace place(const File& f, u32 token) {
        const IrPlace p = f.code.place(f.code.tokens()[token].at);
        return {{}, p.line, p.col + 1};
    }
    bool back_to(const Where& w) {  // (one that is open: what is inside it is done)
        for (size_t k = open_.size(); k-- > 0;)
            if (open_[k].file == w.file && open_[k].def == w.def && w.def != kNone) return open_.resize(k + 1), true;
        return false;
    }

    // GCC: "required for the satisfaction of 'Small<T>' [with T = Big]", at the concept's name.
    void enter(const Said& s, const Error& e) {
        ready(e);
        const Where w = where(s.place);
        if (w.def == kNone || back_to(w)) return;
        // The part of the one around it that names it: the one told of last, else the first there is.
        if (open_.back().def == kNone && open_.back().last == kNone)
            if (const Where asked = where(e.f.place); asked.def != kNone) open_.back().file = asked.file, open_.back().def = asked.def;  // static_assert(Shape<int>)
        Open& top = open_.back();
        const std::string_view name = w.file->code.word(w.token);
        auto names = [&](u32 n) {
            const Node& x = nodes_[n];
            if (!x.file || x.from == kNone) return false;
            for (u32 t = x.from; t < x.to; ++t)
                if (x.file->code.word(t) == name) return true;
            return false;
        };
        if (top.last == kNone || !(names(top.last) || nodes_[top.last].part.text.contains(name))) {
            u32 found = kNone;
            if (top.def != kNone) {
                for (u32 t = top.def; t < top.file->code.tokens().size() && found == kNone && top.file->shape.declaration_at(t) == top.def; ++t)
                    if (top.file->code.word(t) == name) {
                        const u32 n = part_at({top.file, t, top.def});
                        if (n != kNone && !nodes_[n].said) found = n;
                    }
            }
            if (found == kNone) {
                Node n;
                n.part.text = s.text;
                n.part.place = s.place;
                found = add(top.owner, std::move(n));
            }
            open_.back().last = found;
        }
        tell(open_.back().last);
        if (nodes_[open_.back().last].part.why.empty()) nodes_[open_.back().last].part.why = s.why;
        into(w);
    }
    void reason(const Said& s, const Error& e) {
        ready(e);
        const Where w = where(s.place);
        if (w.def != kNone && !back_to(w)) into(w);
        const u32 n = w.def == kNone ? kNone : part_at(w);
        u32 at = n != kNone ? n : loose(s);
        if (s.whole)
            for (u32 up = at; up != kNone; up = nodes_[up].under)
                if (nodes_[up].file && nodes_[up].file->code.word(nodes_[up].from) == "requires") {
                    at = up;
                    break;
                }
        tell(at);
        if (nodes_[at].part.why.empty() || !nodes_[at].part.why.starts_with("with ")) nodes_[at].part.why = s.why;
        nodes_[at].part.place = s.place;
        open_.back().last = at;
    }
    u32 loose(const Said& s) {
        Node n;
        n.part.text = s.why;
        n.part.place = s.place;
        const u32 at = add(open_.back().last == kNone ? open_.back().owner : open_.back().last, std::move(n));
        return at;
    }
    void tell(u32 n) { nodes_[n].said = true; }

    // The part at a token of the definition open: its constraint read, the first time.
    u32 part_at(const Where& w) {
        const Open top = open_.back();
        if (const u32 had = find(top.owner, w); had != kNone) return had;
        const SourceCode& code = w.file->code;
        const auto& tokens = code.tokens();
        u32 end = w.def;
        while (end < tokens.size() && w.file->shape.declaration_at(end) == w.def) ++end;
        for (u32 t = w.def; t < end; ++t) {
            const bool named = code.word(t) == "concept", clause = code.word(t) == "requires";
            if (!named && !clause) continue;
            u32 from = w.file->shape.next(t);
            if (named) from += 2;  // (NAME =)
            else if (code.word(from) == "{") continue;
            if (from >= end) break;
            u32 to = from;
            const Expr x = Constraint(*w.file, end).any(to, named);
            if (w.token >= from && w.token < to) {
                put(top.owner, *w.file, x);
                return find(top.owner, w);
            }
            if (named) break;
            t = std::max(t, to - 1);
        }
        // (template <Shape T>, Shape auto x, static_assert(Shape<int>): the name there.)
        u32 to = w.token;
        const Expr x = Constraint(*w.file, end).any(to, false);
        return put(top.owner, *w.file, x);
    }
    u32 find(u32 under, const Where& w) const {
        for (const u32 k : nodes_[under].kids) {
            const Node& n = nodes_[k];
            if (n.file != w.file || n.from == kNone || w.token < n.from || w.token >= n.to) continue;
            const u32 in = n.kind == Expr::kAtom && n.kids.empty() ? kNone : find(k, w);
            return in == kNone ? k : in;
        }
        return kNone;
    }
    u32 put(u32 under, const File& f, const Expr& x) {
        Node n;
        n.file = &f, n.from = x.from, n.to = x.to, n.kind = x.kind;
        n.part.place = place(f, x.from);
        n.part.text = x.kind == Expr::kAny ? "one of:" : x.kind == Expr::kAll ? "all of:" : x.kind == Expr::kRequires ? text(f, x.from, brace(f, x)) : text(f, x.from, x.to);
        const u32 at = add(under, std::move(n));
        for (const Expr& k : x.kids) put(at, f, k);
        return at;
    }
    static u32 brace(const File& f, const Expr& x) {
        u32 t = x.from;
        while (t < x.to && f.code.word(t) != "{") t = f.code.tokens()[t].match != kNone && f.code.tokens()[t].match > t ? f.code.tokens()[t].match + 1 : t + 1;
        return t;
    }

    // What failed, and from that what was met and what was never looked at.
    bool settle(u32 i) {
        bool failed = nodes_[i].said;
        std::vector<char> each;
        for (const u32 k : std::vector<u32>(nodes_[i].kids)) each.push_back(settle(k)), failed |= each.back() != 0;
        Node& n = nodes_[i];
        n.part.state = failed ? ConceptPart::kFailed : ConceptPart::kMet;
        if (!failed) return n.kids.clear(), false;
        bool before = true;
        for (size_t k = 0; k < n.kids.size(); ++k) {
            Node& kid = nodes_[n.kids[k]];
            if (each[k]) before = false;
            else if (n.kind == Expr::kAny) kid.part.state = ConceptPart::kFailed;
            else if (!before && (n.kind != Expr::kRequires || stops_)) kid.part.state = ConceptPart::kNotChecked;
        }
        return true;
    }
    void write(u32 i, u32 depth, std::vector<ConceptPart>* out) const {
        const Node& n = nodes_[i];
        // (A && is its parts, where what is above it is what they are all of.)
        const bool plain = depth && (n.kind == Expr::kAll && n.part.why.empty() && (n.under == kNone || nodes_[n.under].kind != Expr::kAny));
        if (!plain) out->push_back(n.part), out->back().depth = depth, out->back().place.path = !n.part.place.path.empty() || !n.file ? n.part.place.path : path_of(n.file);
        for (const u32 k : n.kids) write(k, plain ? depth : depth + 1, out);
    }
    std::string path_of(const File* f) const {
        for (const auto& [path, x] : files_)
            if (x.get() == f) return path;
        return {};
    }

    const Source& source_;
    std::map<std::string, std::unique_ptr<File>>& files_;
    std::vector<Node> nodes_;
    std::vector<u32> tops_;
    std::vector<Open> open_;
    bool stops_ = false;
};

}  // namespace

std::vector<ConceptFailure> concept_failures(std::string_view output, const std::function<std::string(const std::string&)>& source) {
    std::vector<ConceptFailure> out;
    std::map<std::string, std::unique_ptr<File>> files;
    for (Error& e : errors_of(output)) {
        if (std::ranges::none_of(e.said, [](const Said& s) { return s.kind != Said::kTemplate; })) continue;
        e.f.parts = Tree(source, files).make(e);
        if (!e.f.parts.empty()) out.push_back(std::move(e.f));
    }
    return out;
}

std::vector<std::string> concept_command(std::vector<std::string> compile, std::string_view version) {
    if (compile.empty()) return compile;
    std::erase_if(compile, [](const std::string& w) { return w == "-c" || w == "-w" || w.starts_with("-fdiagnostics-format=") || w.starts_with("-fconcepts-diagnostics-depth=") || w.starts_with("-fmax-errors=") || w.starts_with("-ferror-limit="); });
    std::vector<std::string> with{"-fsyntax-only", "-w"};
    if (version.contains("clang version")) with.insert(with.end(), {"-ferror-limit=0", "-ftemplate-backtrace-limit=0", "-fno-color-diagnostics", "-fno-caret-diagnostics"});
    else if (version.contains("Free Software Foundation") || version.contains("(GCC)")) with.insert(with.end(), {"-fmax-errors=0", "-fconcepts-diagnostics-depth=50", "-fdiagnostics-color=never", "-fno-diagnostics-show-caret"});
    compile.insert(compile.begin() + 1, with.begin(), with.end());
    return compile;
}

}  // namespace blit
