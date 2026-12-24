#include "cxxexpand.hpp"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <set>
#include <tuple>

#include "cxxshape.hpp"
#include "cxxtext.hpp"
#include "strutil.hpp"

namespace blit {
namespace {

constexpr u32 kNone = SourceCode::kNone;

bool any_of(std::string_view w, std::initializer_list<std::string_view> list) { return std::ranges::find(list, w) != list.end(); }
bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

void replace_all(std::string* s, std::string_view from, std::string_view to) {
    for (size_t at = 0; (at = s->find(from, at)) != std::string::npos; at += to.size()) s->replace(at, from.size(), to);
}

std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// A variable's declaration: int (&__range1)[3], void (*f)(int), int a[3].
std::string declared(const std::string& type, const std::string& name) {
    for (const std::string_view hole : {"(*)", "(&)", "(&&)"})
        if (const size_t at = type.find(hole); at != std::string::npos) return type.substr(0, at + hole.size() - 1) + name + type.substr(at + hole.size() - 1);
    if (type.ends_with(']'))
        if (const size_t at = type.rfind('['); at != std::string::npos) return type.substr(0, at) + " " + name + type.substr(at);
    return type + " " + name;
}

std::string without_const(std::string type) {
    if (type.starts_with("const ")) type.erase(0, 6);
    return type;
}

}  // namespace

std::string cxx_lambda_name(u32 line, u32 col) { return "__lambda_" + std::to_string(line) + "_" + std::to_string(col); }

std::string cxx_type_text(std::string_view type) {
    std::string s(type);
    // (lambda at sum.cpp:14:14)
    for (size_t at = 0; (at = s.find("(lambda at ")) != std::string::npos;) {
        const size_t end = s.find(')', at), col = s.rfind(':', end), line = col == std::string::npos || col <= at ? col : s.rfind(':', col - 1);
        if (end == std::string::npos || line == std::string::npos || line <= at) return {};
        s.replace(at, end + 1 - at, "__lambda_" + s.substr(line + 1, col - line - 1) + "_" + s.substr(col + 1, end - col - 1));
    }
    for (const char* nameless : {"(anonymous namespace)::", "{anonymous}::"}) replace_all(&s, nameless, "");
    if (s.find("(unnamed") != std::string::npos || s.find("(anonymous") != std::string::npos || s.find("dependent type") != std::string::npos || s.find("type-parameter-") != std::string::npos ||
        s.find("NULL TYPE") != std::string::npos || s.find("bound member") != std::string::npos)
        return {};
    s = short_type_names(s);
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        // (`int *` and `int &` with the sign to the type, `int (*)(int)` as it is.)
        if (s[i] == ' ' && i + 1 < s.size() && (s[i + 1] == '*' || s[i + 1] == '&')) continue;
        out += s[i];
        if ((s[i] == '*' || s[i] == '&') && i + 1 < s.size() && word_char(s[i + 1])) out += ' ';
    }
    return out;
}

// ---------------------------------------------------------------- the writer

struct CxxExpansion::Source {
    std::string text;
    SourceCode code;
    CxxShape shape;
    explicit Source(std::string t) : text(std::move(t)), code(text), shape(code) {}
    Source(const Source&) = delete;
};

// Text as it is written, each byte with its place in the source and what it was written for.
struct CxxExpansion::Out {
    std::string text;
    std::vector<u32> place, whose;
    void add(std::string_view s, u32 at, u32 who) {
        text += s;
        place.resize(text.size(), at);
        whose.resize(text.size(), who);
    }
    void add(const Out& o) {
        text += o.text;
        place.insert(place.end(), o.place.begin(), o.place.end());
        whose.insert(whose.end(), o.whose.begin(), o.whose.end());
    }
};

struct CxxExpansion::Writer {
    struct Edit {
        CxxSpan at;             // (from == to: put in before it)
        u32 order = 0;
        u32 who = 0;            // (things, from 1)
        std::function<void(Out&, size_t)> write;  // (the edits inside it: from that one on)
        bool insert() const { return at.from == at.to; }
    };
    struct Block {              // a statement whose temporaries are named
        const CxxShape::Statement* statement = nullptr;
        std::vector<u32> temporaries;
    };

    CxxExpansion& x;
    const Source& s;
    const std::vector<SourceCode::Token>& tokens;
    std::string unit = "    ";  // an indentation
    std::vector<Edit> edits;
    std::set<std::string> classes;          // the lambdas' that are written
    std::map<u32, size_t> edit_of_temp;     // CxxFacts::temporaries -> edits
    std::map<u32, std::string> temp_name;
    std::map<u32, u32> lead_of_temp;        // the first of its statement's, which its state is
    std::map<u32, std::vector<u32>> loop_temps;
    std::vector<u32> outer;                 // each lambda's: the one it is in (kNone: none)

    explicit Writer(CxxExpansion& e) : x(e), s(*e.source_), tokens(s.code.tokens()) {
        for (size_t at = 0; at < s.text.size(); at = std::min(s.text.find('\n', at), s.text.size() - 1) + 1) {
            const size_t end = s.text.find_first_not_of(" \t", at);
            if (end == std::string::npos || end == at || s.text[end] == '\n' || s.text[end] == '*' || s.text[end] == '/') continue;
            unit = s.text[at] == '\t' ? "\t" : s.text.substr(at, std::min<size_t>(end - at, 8));
            break;
        }
    }

    // ------------------------------------------------ what is there to write

    u8 state(Kind kind, u32 index) const {
        const auto it = x.state_.find({kind, index});
        return it == x.state_.end() ? 0 : it->second;
    }
    // A type as it is to be written ("": it cannot be).
    std::string type(const CxxType& t, u8 state) const {
        if (state >= kUnnamed) return {};
        const std::string& w = (state ? t.full : t.name).empty() ? (state ? t.name : t.full) : (state ? t.full : t.name);
        for (size_t at = 0; (at = w.find("__lambda_", at)) != std::string::npos;) {
            size_t end = at;
            while (end < w.size() && word_char(w[end])) ++end;
            if (!classes.contains(w.substr(at, end - at))) return {};
            at = end;
        }
        return w;
    }
    u32 token(u32 offset) const { return s.code.token_at(offset); }
    std::string_view word(u32 t) const { return s.code.word(t); }
    // The spaces a line starts with, by a place on it, and whether that place is the first thing on it.
    std::string indent(u32 at) const {
        const size_t line = at ? s.text.rfind('\n', at - 1) + 1 : 0;  // (npos + 1: 0)
        return s.text.substr(line, std::min<size_t>(s.text.find_first_not_of(" \t", line), at) - line);
    }
    bool first_on_line(u32 at) const {
        const size_t line = at ? s.text.rfind('\n', at - 1) + 1 : 0;
        return s.text.find_first_not_of(" \t", line) >= at;
    }
    // What is about to be written for a statement starts a line; its indentation.
    std::string own_line(Out& o, u32 at, u32 who) const {
        if (first_on_line(at)) return indent(at);
        const std::string in = indent(at) + unit;
        while (!o.text.empty() && o.text.back() == ' ') o.text.pop_back(), o.place.pop_back(), o.whose.pop_back();
        o.add("\n" + in, at, who);
        return in;
    }
    u32 statement_end(const CxxShape::Statement& st) const { return tokens[st.to - 1].to; }

    void edit(CxxSpan at, u32 order, Kind kind, u32 index, std::function<void(Out&, size_t)> write) {
        const auto it = std::ranges::find(x.things_, Thing{kind, index});
        const u32 who = static_cast<u32>(it - x.things_.begin()) + 1;
        if (it == x.things_.end()) x.things_.push_back({kind, index});
        edits.push_back({at, order, who, std::move(write)});
    }

    // ------------------------------------------------ copying

    // A piece of the source with the edits inside it made, from the k-th on.
    void copy(Out& o, u32 from, u32 to, size_t k, u32 who) const {
        u32 at = from;
        for (; k < edits.size() && edits[k].at.from < to; ++k) {
            const Edit& e = edits[k];
            if (e.at.from < at || e.at.to > to) continue;
            source(o, at, e.at.from, who);
            e.write(o, k + 1);
            at = e.at.to;
        }
        source(o, at, to, who);
    }
    void source(Out& o, u32 from, u32 to, u32 who) const {
        for (u32 i = from; i < to; ++i) o.text += s.text[i], o.place.push_back(i), o.whose.push_back(who);
    }
    // The statements between two braces (or one), on lines of their own with an indentation.
    void body(Out& o, u32 from, u32 to, size_t k, u32 who, const std::string& in) const {
        while (from < to && std::string_view(" \t\r\n").contains(s.text[from])) ++from;
        while (to > from && std::string_view(" \t\r\n").contains(s.text[to - 1])) --to;
        if (from >= to) return;
        // (How far in they were: the first that starts a line, else the next line.)
        std::string was = indent(from);
        if (!first_on_line(from)) {
            was += unit;
            for (size_t nl = s.text.find('\n', from); nl < to; nl = s.text.find('\n', nl + 1)) {
                const size_t text = s.text.find_first_not_of(" \t", nl + 1);
                if (text >= to || s.text[text] == '\n' || s.text[text] == '#') continue;
                was = s.text.substr(nl + 1, text - nl - 1);
                break;
            }
        }
        Out lines;
        copy(lines, from, to, k, who);
        if (lines.text.starts_with("\n" + was)) {  // (what starts with a line of its own: it has that already)
            const auto n = static_cast<std::ptrdiff_t>(was.size() + 1);
            lines.text.erase(0, was.size() + 1);
            lines.place.erase(lines.place.begin(), lines.place.begin() + n);
            lines.whose.erase(lines.whose.begin(), lines.whose.begin() + n);
        }
        o.add(in, from, who);
        for (size_t at = 0; at < lines.text.size();) {
            const size_t nl = std::min(lines.text.find('\n', at), lines.text.size() - 1) + 1;
            for (size_t i = at; i < nl; ++i) o.text += lines.text[i], o.place.push_back(lines.place[i]), o.whose.push_back(lines.whose[i]);
            at = nl;
            if (at >= lines.text.size()) break;
            const u32 t = token(lines.place[at - 1]);
            const bool in_string = t != kNone && tokens[t].kind == SourceCode::kString;
            if (was == in || in_string || lines.text.compare(at, was.size(), was) != 0 || std::string_view("\n#").contains(lines.text[std::min(at + was.size(), lines.text.size() - 1)])) continue;
            o.add(in, lines.place[at], lines.whose[at]);
            at += was.size();
        }
        o.add("\n", to, who);
    }

    // ------------------------------------------------ a conversion, a temporary

    // Whether .x can follow it as it is: names, members, calls and indexes.
    bool postfix(CxxSpan at) const {
        u32 t = token(at.from);
        if (t == kNone || tokens[t].kind != SourceCode::kWord) return false;
        for (; t < tokens.size() && tokens[t].at < at.to; ++t) {
            if (tokens[t].kind != SourceCode::kMark || any_of(word(t), {".", "->", "::"})) continue;
            if (tokens[t].match == kNone || tokens[t].match <= t || word(t) == "{") return false;
            t = tokens[t].match;
        }
        return true;
    }
    void convert(Out& o, u32 at, u32 who, CxxFacts::How how, const std::string& to, bool braces, bool simple, const std::function<void()>& what) const {
        if (how == CxxFacts::How::kOperator) {
            if (!simple) o.add("(", at, who);
            what();
            o.add(simple ? ".operator " : ").operator ", at, who);
            return o.add(to + "()", at, who);
        }
        o.add(how == CxxFacts::How::kCast ? "static_cast<" + to + ">(" : without_const(to) + (braces ? "" : "("), at, who);
        what();
        if (!braces) o.add(")", at, who);
    }
    void conversions() {
        for (u32 i = 0; i < x.facts_.conversions.size(); ++i) {
            const CxxFacts::Conversion& c = x.facts_.conversions[i];
            const u8 st = state(kConversion, i);
            const std::string to = type(c.type, st);
            if (to.empty()) continue;
            // (T((a, b)): not two things given to T.)
            bool list = false;
            for (u32 t = token(c.at.from); c.how == CxxFacts::How::kConstruct && t < tokens.size() && tokens[t].at < c.at.to; ++t) {
                list |= word(t) == ",";
                if (tokens[t].match != kNone && tokens[t].match > t) t = tokens[t].match;
            }
            // (T a(U(b)); would declare a function: T a((U(b)));.)
            const u32 first = token(c.at.from);
            const bool function = c.how == CxxFacts::How::kConstruct && first != kNone && first > 2 && word(first - 1) == "(" && tokens[first].kind == SourceCode::kWord && tokens[first].to == c.at.to &&
                                  tokens[first - 2].kind == SourceCode::kWord && (tokens[first - 3].kind == SourceCode::kWord ? word(first - 3) != "return" : word(first - 3) == ">");
            edit(c.at, c.order, kConversion, i, [this, &c, to, list, function](Out& o, size_t k) {
                const u32 who = edits[k - 1].who;
                if (function) o.add("(", c.at.from, who);
                convert(o, c.at.from, who, c.how, to, s.text[c.at.from] == '{', postfix(c.at), [&] {
                    if (list) o.add("(", c.at.from, who);
                    copy(o, c.at.from, c.at.to, k, who);
                    if (list) o.add(")", c.at.from, who);
                });
                if (function) o.add(")", c.at.from, who);
            });
        }
        for (u32 i = 0; i < x.facts_.compounds.size(); ++i) {
            const CxxFacts::Compound& c = x.facts_.compounds[i];
            const u8 st = state(kCompound, i);
            const std::string worked = type(c.worked, st), to = type(c.type, st);
            if (worked.empty() || to.empty()) continue;
            edit(c.at, c.order, kCompound, i, [this, &c, worked, to](Out& o, size_t k) {
                const u32 who = edits[k - 1].who, at = c.at.from;
                const u32 first = token(c.right.from);
                const bool one = first != kNone && tokens[first].to >= c.right.to;
                copy(o, c.left.from, c.left.to, k, who);
                o.add(" = static_cast<" + to + ">(" + (worked == to ? std::string() : "static_cast<" + worked + ">("), at, who);
                copy(o, c.left.from, c.left.to, k, who);
                o.add((worked == to ? " " : ") ") + c.op + (one ? " " : " ("), at, who);
                copy(o, c.right.from, c.right.to, k, who);
                o.add(one ? ")" : "))", at, who);
            });
        }
    }

    // `T __temp1 = ...;`, on a line of its own.
    void temporary(Out& o, u32 i, const std::string& in, u32 who) const {
        const CxxFacts::Temporary& t = x.facts_.temporaries[i];
        const std::string as = type(t.type, state(kTemporary, lead_of_temp.at(i)));
        o.add(in + declared(as.empty() ? "auto" : as, temp_name.at(i)) + " = ", t.at.from, who);
        copy(o, t.at.from, t.at.to, edit_of_temp.at(i) + 1, who);
        o.add(";\n", t.at.from, who);
    }
    void temporaries() {
        std::map<u32, Block> blocks;  // by their statement's first token
        std::vector<u32> named;
        for (u32 i = 0; i < x.facts_.temporaries.size(); ++i) {
            const CxxFacts::Temporary& t = x.facts_.temporaries[i];
            const u32 at = token(t.at.from);
            if (at == kNone || state(kTemporary, i) == kLeft) continue;
            CxxFacts::Life life = t.life;
            const CxxShape::Statement* const st = life == CxxFacts::Life::kInPlace ? nullptr : s.shape.statement_at(at, life == CxxFacts::Life::kExtended);
            if (!st) life = CxxFacts::Life::kInPlace;
            if (life == CxxFacts::Life::kInPlace) {
                const std::string as = type(t.type, state(kTemporary, i));
                edit(t.at, t.order, kTemporary, i, [this, as, at = t.at](Out& o, size_t k) {
                    const u32 who = edits[k - 1].who;
                    o.add(as.empty() ? "/* a temporary */ " : "/* a temporary " + as + " */ ", at.from, who);
                    copy(o, at.from, at.to, k, who);
                });
                continue;
            }
            named.push_back(i);
            if (life == CxxFacts::Life::kStatement) {
                Block& b = blocks[st->from];
                b.statement = st;
                b.temporaries.push_back(i);
                continue;
            }
            u32 loop = kNone;  // (in the range of a loop: a variable of the loop's own block)
            for (u32 l = 0; l < x.facts_.loops.size(); ++l)
                if (token(x.facts_.loops[l].at) == st->from) loop = l;
            if (loop != kNone) {
                loop_temps[loop].push_back(i);
                continue;
            }
            const u32 before = tokens[st->from].at;
            edit({before, before}, 0x80000000u + i, kTemporary, i, [this, i, before](Out& o, size_t k) {
                const u32 who = edits[k - 1].who;
                const std::string in = own_line(o, before, who);
                temporary(o, i, "", who);
                o.add(in, before, who);
            });
        }
        for (const auto& [first, b] : blocks) {
            // (All of a statement's or none: naming only some would change their order.)
            const u32 lead = b.temporaries.front();
            const u32 from = tokens[first].at, to = statement_end(*b.statement);
            if (std::ranges::any_of(b.temporaries, [&](u32 i) { return state(kTemporary, i) == kLeft; })) continue;
            edit({from, to}, 0, kTemporary, lead, [this, b, from, to](Out& o, size_t k) {
                const u32 who = edits[k - 1].who;
                const std::string in = own_line(o, from, who);
                o.add("{\n", from, who);
                for (const u32 i : b.temporaries) temporary(o, i, in + unit, who);
                body(o, from, to, k, who, in + unit);
                o.add(in + "}", from, who);
            });
        }
        u32 n = 0;
        for (const u32 i : named) {
            const CxxFacts::Temporary& t = x.facts_.temporaries[i];
            bool block = true;
            u32 lead = i;
            if (t.life == CxxFacts::Life::kStatement) {
                const Block& b = blocks.at(s.shape.statement_at(token(t.at.from), false)->from);
                lead = b.temporaries.front();
                block = std::ranges::none_of(b.temporaries, [&](u32 k) { return state(kTemporary, k) == kLeft; });
            }
            if (!block) continue;
            temp_name[i] = "__temp" + std::to_string(++n);
            lead_of_temp[i] = lead;
            const std::string as = type(t.type, state(kTemporary, lead));
            const std::string use = !t.moved ? temp_name[i] : "static_cast<" + (as.empty() ? "decltype(" + temp_name[i] + ")" : as) + "&&>(" + temp_name[i] + ")";
            edit(t.at, t.order, kTemporary, lead, [this, use, at = t.at.from](Out& o, size_t k) { o.add(use, at, edits[k - 1].who); });
        }
    }

    // ------------------------------------------------ a range loop

    void loops() {
        u32 n = 0;
        std::vector<u32> by_place(x.facts_.loops.size());
        for (u32 i = 0; i < by_place.size(); ++i) by_place[i] = i;
        std::ranges::sort(by_place, {}, [&](u32 i) { return x.facts_.loops[i].at; });
        for (const u32 i : by_place) {
            const CxxFacts::Loop& l = x.facts_.loops[i];
            const u32 t = token(l.at);
            if (t == kNone || word(t) != "for" || state(kLoop, i) == kLeft) continue;
            const u32 open = s.shape.next(t);
            const CxxShape::Statement* const st = s.shape.statement_at(t, false);
            if (word(open) != "(" || tokens[open].match == kNone || !st || st->from != t) continue;
            const u32 close = tokens[open].match;
            u32 semi = kNone, colon = kNone;
            for (u32 k = open + 1; k < close; ++k) {
                if (word(k) == ";") semi = k;
                if (word(k) == ":" && colon == kNone) colon = k;
                if (tokens[k].match != kNone && tokens[k].match > k) k = tokens[k].match;
            }
            if (colon == kNone || colon + 1 >= close || (semi != kNone ? semi : open) + 1 >= colon) continue;
            const std::string num = std::to_string(++n);
            edit({l.at, statement_end(*st)}, 0, kLoop, i, [this, i, &l, num, open, semi, colon, close, end = statement_end(*st)](Out& o, size_t k) { loop(o, k, i, l, num, open, semi, colon, close, end); });
        }
    }
    void loop(Out& o, size_t k, u32 i, const CxxFacts::Loop& l, const std::string& num, u32 open, u32 semi, u32 colon, u32 close, u32 end) const {
        const u32 who = edits[k - 1].who, at = l.at;
        const u8 st = state(kLoop, i);
        const std::string out = own_line(o, at, who), in = out + unit, range = "__range" + num, begin = "__begin" + num, stop = "__end" + num;
        auto line = [&](const CxxType& t, const char* other, const std::string& name, const std::string& is) {
            const std::string as = type(t, st);
            o.add(in + declared(as.empty() ? other : as, name) + " = " + is, at, who);
        };
        auto of_range = [&](std::string text) {
            replace_all(&text, "%", range);
            return text + ";\n";
        };
        o.add("{\n", at, who);
        if (semi != kNone) {
            o.add(in, at, who);
            copy(o, tokens[open + 1].at, tokens[semi].to, k, who);
            o.add("\n", at, who);
        }
        if (const auto it = loop_temps.find(i); it != loop_temps.end())
            for (const u32 t : it->second)
                if (temp_name.contains(t)) temporary(o, t, in, who);
        line(l.range, "auto&&", range, "");
        copy(o, tokens[colon + 1].at, tokens[close - 1].to, k, who);
        o.add(";\n", at, who);
        line(l.begin, "auto", begin, of_range(l.begins));
        line(l.end, "auto", stop, of_range(l.ends));
        o.add(in + "for (; " + begin + " != " + stop + "; ++" + begin + ") {\n" + in + unit, at, who);
        // The item: with the type `auto` stands for, where that is one name's.
        const u32 first = (semi != kNone ? semi : open) + 1, name = colon - 1;
        const std::string item = type(l.item, st), converts = type(l.converts, st);
        bool stands = false, whole = tokens[name].kind != SourceCode::kWord || word(first) == "[";
        for (u32 t = first; t < colon; ++t) stands |= word(t) == "auto";
        if (whole || !stands || item.empty()) copy(o, tokens[first].at, tokens[name].to, k, who);
        else o.add(declared(item, std::string(word(name))), tokens[first].at, who);
        o.add(" = ", at, who);
        if (converts.empty()) o.add("*" + begin, at, who);
        else convert(o, at, who, l.how, converts, false, false, [&] { o.add("*" + begin, at, who); });
        o.add(";\n", at, who);
        const u32 b = s.shape.next(close);
        if (word(b) == "{" && tokens[b].match != kNone) body(o, tokens[b].to, tokens[tokens[b].match].at, k, who, in + unit);
        else body(o, tokens[b].at, end, k, who, in + unit);
        o.add(in + "}\n" + out + "}", at, who);
    }

    // ------------------------------------------------ a lambda

    // What one of a lambda's captures is made from, as its [ ] says it (none: by its name alone).
    struct Written {
        std::string_view name;
        CxxSpan init;
        bool pack = false, ref = false;
    };
    std::vector<Written> written(const CxxShape::Lambda& l) const {
        std::vector<Written> out;
        for (u32 t = l.open + 1; t < l.close;) {
            u32 to = t;
            while (to < l.close && word(to) != ",") to = tokens[to].match != kNone && tokens[to].match > to ? tokens[to].match + 1 : to + 1;
            Written w;
            u32 k = t;
            for (; k < to && tokens[k].kind != SourceCode::kWord; ++k) w.pack |= word(k) == "...", w.ref |= word(k) == "&";
            if (k < to) {
                w.name = word(k++);
                if (k < to && word(k) == "...") w.pack = true;
                else if (k < to && word(k) == "=" && k + 1 < to) w.init = {tokens[k + 1].at, tokens[to - 1].to};
                else if (k + 1 < to && (word(k) == "{" || word(k) == "(")) w.init = {tokens[k + 1].at, tokens[to - 2].to};
                out.push_back(w);
            }
            t = to + 1;
        }
        return out;
    }
    const CxxFacts::Capture* self_of(u32 lambda) const {
        const auto& c = x.facts_.lambdas[lambda].captures;
        const auto it = std::ranges::find_if(c, [](const CxxFacts::Capture& k) { return k.name == "this"; });
        return it == c.end() ? nullptr : &*it;
    }
    bool can_write(u32 i) const {
        const CxxFacts::Lambda& l = x.facts_.lambdas[i];
        const u32 t = token(l.at);
        const CxxShape::Lambda* const at = t == kNone ? nullptr : s.shape.lambda_at(t);
        if (!at || state(kLambda, i) == kLeft) return false;
        for (const Written& w : written(*at))
            if (w.pack) return false;
        // (One in it that the compiler said nothing of may use the same `this`.)
        for (u32 k = self_of(i) ? at->body + 1 : at->body_end; k < at->body_end; ++k)
            if (s.shape.lambda_at(k) && std::ranges::find(x.facts_.lambdas, tokens[k].at, &CxxFacts::Lambda::at) == x.facts_.lambdas.end()) return false;
        return std::ranges::none_of(l.captures, [](const CxxFacts::Capture& c) { return c.type.full.find('[') != std::string::npos || (c.name != "this" && !c.type.known() && c.type.full.empty() && c.name.empty()); });
    }
    void lambdas() {
        const std::vector<CxxFacts::Lambda>& all = x.facts_.lambdas;
        std::vector<char> yes(all.size());
        outer.assign(all.size(), kNone);
        std::vector<const CxxShape::Lambda*> shape(all.size());
        for (u32 i = 0; i < all.size(); ++i) {
            yes[i] = can_write(i);
            shape[i] = token(all[i].at) == kNone ? nullptr : s.shape.lambda_at(token(all[i].at));
        }
        for (u32 i = 0; i < all.size(); ++i)
            for (u32 k = 0; k < all.size(); ++k)
                if (k != i && shape[k] && shape[i] && tokens[shape[k]->body].at < all[i].at && all[i].at < tokens[shape[k]->body_end].at && (outer[i] == kNone || all[outer[i]].at < all[k].at)) outer[i] = k;
        // (One left as it is that uses `this` leaves those around it so: they have no other `this` to give it.)
        for (bool more = true; std::exchange(more, false);)
            for (u32 i = 0; i < all.size(); ++i)
                if (!yes[i] && self_of(i) && outer[i] != kNone && yes[outer[i]]) yes[outer[i]] = false, more = true;
        for (u32 i = 0; i < all.size(); ++i)
            if (yes[i]) classes.insert(class_of(all[i].at));
        for (u32 i = 0; i < all.size(); ++i) {
            if (!yes[i]) continue;
            const CxxFacts::Lambda& l = all[i];
            const CxxShape::Lambda* const at = shape[i];
            bool generic = at->types != kNone;
            if (at->params != kNone)
                for (u32 t = at->params; t < at->params_end; ++t) generic |= word(t) == "auto";
            // (One in what another captures before that one, which may have a member of its class.)
            // (A class of a function's own has no templates in it: outside the function, then.)
            const CxxShape::Statement* const st = generic ? nullptr : s.shape.statement_at(at->open, true);
            const u32 where = st ? st->from : s.shape.declaration_at(at->open);
            if (where == kNone) continue;
            const u32 before = tokens[where].at;
            edit({before, before}, 0x7fffffffu - l.order, kLambda, i, [this, i, at, before](Out& o, size_t k) {
                const u32 who = edits[k - 1].who;
                const std::string in = own_line(o, before, who);
                lambda_class(o, k, i, *at, in);
                o.add("\n" + in, before, who);
            });
            edit({l.at, tokens[at->body_end].to}, l.order, kLambda, i, [this, i, at](Out& o, size_t k) { lambda_made(o, k, i, *at); });
            const CxxFacts::Capture* const self = self_of(i);
            for (const CxxFacts::Self& use : l.self) {
                const u32 t = token(use.at);
                if (!self || t == kNone) continue;
                const std::string as = !use.implied ? (self->ref ? "__this" : "(&__this)") : "__this" + std::string(self->ref ? "->" : ".") + std::string(word(t));
                edit({use.at, tokens[t].to}, ~0u, kLambda, i, [this, as, place = use.at](Out& o, size_t k) { o.add(as, place, edits[k - 1].who); });
            }
        }
    }
    std::string class_of(u32 at) const {
        const IrPlace p = s.code.place(at);
        return cxx_lambda_name(p.line, p.col + 1);
    }
    static std::string member(const CxxFacts::Capture& c) { return c.name == "this" ? "__this" : c.name; }

    // The `this` a lambda is given, or *this: the one of the lambda it is in, where it is in one.
    std::string self_given(u32 i, const CxxFacts::Capture& c) const {
        const CxxFacts::Capture* const from = outer[i] == kNone || !classes.contains(class_of(x.facts_.lambdas[outer[i]].at)) ? nullptr : self_of(outer[i]);
        const std::string self = !from ? "this" : from->ref ? "__this" : "&__this";
        return c.ref ? self : from && !from->ref ? "__this" : "*" + self;
    }

    // struct __lambda_14_14 { its captures; its operator() };
    void lambda_class(Out& o, size_t k, u32 i, const CxxShape::Lambda& at, const std::string& in) const {
        const CxxFacts::Lambda& l = x.facts_.lambdas[i];
        const u32 who = edits[k - 1].who, place = l.at;
        const u8 st = state(kLambda, i);
        const std::string name = class_of(l.at), deeper = in + unit;
        const std::vector<Written> given = written(at);
        // (The edits in the lambda's text come after the one that puts its class before the statement.)
        std::string members;
        for (const CxxFacts::Capture& c : l.captures) {
            std::string as = type(c.type, st);
            if (as.empty()) {
                // A type the compiler did not name: the one what it is made from has.
                const auto w = std::ranges::find(given, c.name, &Written::name);
                const bool made = w != given.end() && w->init.known();
                const std::string from = made ? s.text.substr(w->init.from, w->init.to - w->init.from) : c.name == "this" ? self_given(i, c) : c.name;
                as = name + "_" + member(c);
                o.add("using " + as + " = __typeof__(" + from + ");\n" + in, place, who);
                if (c.ref && c.name != "this") as += "&";
            }
            members += deeper + declared(as, member(c)) + ";\n";
        }
        o.add("struct " + name + " {\n" + members, place, who);
        std::string specs, front;
        bool constant = true, fixed = st > 0 && l.is_constexpr;
        for (u32 t = (at.params == kNone ? at.types == kNone ? at.close : at.types_end : at.params_end) + 1; t < at.body; ++t) {
            const std::string_view w = word(t);
            if (w == "mutable") constant = false;
            else if (w == "static") constant = false, front += "static ";
            else if (w == "constexpr") fixed = true;
            else if (w == "consteval") front += "consteval ";
            else {  // (noexcept, a requires, -> T: as they are)
                specs = " " + s.text.substr(tokens[t].at, tokens[at.body - 1].to - tokens[t].at);
                break;
            }
        }
        if (fixed && !front.contains("consteval")) front += "constexpr ";
        std::string result = type(l.result, st);
        if (specs.contains("->") || result.empty() || result.contains("(") || result.contains("__lambda_")) result = "auto";
        // Its parameters, each `auto` a type of a template's.
        std::vector<u32> autos;
        if (at.params != kNone) {
            if (word(at.params + 1) == "this") constant = false;
            for (u32 t = at.params + 1; t < at.params_end; ++t)
                if (word(t) == "auto" && (word(t - 1) == "const" || word(t - 1) == "volatile" || word(t - 1) == "this" || (tokens[t - 1].kind != SourceCode::kWord && word(t - 1) != ">"))) autos.push_back(t);
        }
        std::string types = at.types == kNone ? "" : s.text.substr(tokens[at.types].to, tokens[at.types_end].at - tokens[at.types].to);
        for (size_t n = 0; n < autos.size(); ++n) {
            const bool pack = word(autos[n] + 1) == "..." || (word(autos[n] + 1).starts_with("&") && word(autos[n] + 2) == "...");
            types += (types.empty() ? "" : ", ") + std::string(pack ? "class... __T" : "class __T") + std::to_string(n + 1);
        }
        auto parameters = [&] {
            if (at.params == kNone) return o.add("()", place, who);
            u32 from = tokens[at.params].at;
            for (size_t n = 0; n < autos.size(); ++n) {
                copy(o, from, tokens[autos[n]].at, k, who);
                o.add("__T" + std::to_string(n + 1), tokens[autos[n]].at, who);
                from = tokens[autos[n]].to;
            }
            copy(o, from, tokens[at.params_end].to, k, who);
        };
        auto does = [&](const std::string& deep) {
            const u32 from = tokens[at.body].to, to = tokens[at.body_end].at;
            if (s.text.find_first_not_of(" \t\r\n", from) >= to) return o.add(" {}\n", place, who);
            o.add(" {\n", tokens[at.body].at, who);
            body(o, from, to, k, who, deep + unit);
            o.add(deep + "}\n", tokens[at.body_end].at, who);
        };
        if (!types.empty()) o.add(deeper + "template <" + types + ">\n", place, who);
        o.add(deeper + front + result + " operator()", place, who);
        parameters();
        o.add((constant ? " const" : "") + specs, place, who);
        does(deeper);
        if (const std::string to = types.empty() ? type(l.pointer, st) : std::string(); !to.empty()) {
            // (As a pointer to a function: a static one that does the same.)
            o.add(deeper + front + "static " + result + " __invoke", place, who);
            parameters();
            o.add(specs, place, who);
            does(deeper);
            o.add(deeper + "using __pointer = " + to + ";\n" + deeper + "constexpr operator __pointer() const { return __invoke; }\n", place, who);
        }
        o.add(in + "};", place, who);
    }
    // The lambda itself: an object of its class, given what it captures.
    void lambda_made(Out& o, size_t k, u32 i, const CxxShape::Lambda& at) const {
        const CxxFacts::Lambda& l = x.facts_.lambdas[i];
        const u32 who = edits[k - 1].who;
        const std::vector<Written> given = written(at);
        o.add(class_of(l.at) + "{", l.at, who);
        bool some = false;
        for (const CxxFacts::Capture& c : l.captures) {
            if (std::exchange(some, true)) o.add(", ", l.at, who);
            const auto w = std::ranges::find(given, c.name, &Written::name);
            if (c.name == "this") {
                o.add(self_given(i, c), l.at, who);
            } else if (w != given.end() && w->init.known()) {
                copy(o, w->init.from, w->init.to, k, who);
            } else {
                o.add(c.name, l.at, who);
            }
        }
        o.add("}", l.at, who);
    }

    // ------------------------------------------------ all of it

    void write(Out& o) {
        lambdas();
        conversions();
        temporaries();
        loops();
        std::ranges::stable_sort(edits, [](const Edit& a, const Edit& b) {
            return std::tuple(a.at.from, !a.insert(), ~a.at.to, a.order) < std::tuple(b.at.from, !b.insert(), ~b.at.to, b.order);
        });
        // One that is half in another cannot be made: the inner goes.
        std::vector<Edit> fit;
        std::vector<CxxSpan> open;
        for (Edit& e : edits) {
            while (!open.empty() && open.back().to <= e.at.from) open.pop_back();
            if (!open.empty() && e.at.to > open.back().to) continue;
            if (!e.insert()) open.push_back(e.at);
            fit.push_back(std::move(e));
        }
        edits = std::move(fit);
        for (size_t k = 0; k < edits.size(); ++k) {
            const Thing& t = x.things_[edits[k].who - 1];
            if (t.kind != kTemporary || edits[k].insert()) continue;
            for (const auto& [i, name] : temp_name)
                if (x.facts_.temporaries[i].at == edits[k].at && x.facts_.temporaries[i].order == edits[k].order && !edit_of_temp.contains(i)) {
                    edit_of_temp[i] = k;
                    break;
                }
        }
        copy(o, 0, static_cast<u32>(s.text.size()), 0, 0);
    }
};

CxxExpansion::CxxExpansion(std::string name, std::string by, std::string source, CxxFacts facts)
    : name_(std::move(name)), by_(std::move(by)), source_(std::make_unique<const Source>(std::move(source))), facts_(std::move(facts)) {
    make();
}
CxxExpansion::~CxxExpansion() = default;

void CxxExpansion::make() {
    things_.clear();
    Out o;
    Writer w(*this);
    w.write(o);
    body_ = std::move(o.text);
    place_ = std::move(o.place);
    whose_ = std::move(o.whose);
    std::ranges::fill(counts_, 0);
    for (const Thing& t : things_)
        if (t.kind == kTemporary) counts_[kTemporary] = 0;
        else ++counts_[t.kind];
    // (A statement's temporaries are one thing, taken back together.)
    counts_[kTemporary] = static_cast<u32>(w.temp_name.size() + static_cast<size_t>(std::ranges::count_if(w.edits, [&](const Writer::Edit& e) {
        return things_[e.who - 1].kind == kTemporary && !w.temp_name.contains(things_[e.who - 1].index);
    })));
    left_ = static_cast<u32>(std::ranges::count_if(state_, [](const auto& t) { return t.second == kLeft; }));
    // Each line's place: that of the first of its text that is the source's own, else what it was written for.
    body_lines_.clear();
    for (size_t at = 0; at < body_.size();) {
        const size_t nl = std::min(body_.find('\n', at), body_.size());
        size_t k = at;
        while (k < nl && !(body_[k] != ' ' && body_[k] != '\t' && place_[k] < source_->text.size() && source_->text[place_[k]] == body_[k] && (k + 1 >= nl || place_[k + 1] == place_[k] + 1))) ++k;
        if (k == nl) k = std::min(at, body_.size() - 1);
        body_lines_.push_back(source_->code.place(place_[k]).line);
        at = nl + 1;
    }
    heading();
}

std::string CxxExpansion::counts() const {
    static constexpr const char* kCounted[][2] = {{"lambda", "lambdas"}, {"range loop", "range loops"}, {"conversion", "conversions"}, {"", ""}, {"temporary", "temporaries"}};
    std::string out;
    for (const Kind k : {kLambda, kLoop, kConversion, kTemporary}) {
        const u32 n = counts_[k] + (k == kConversion ? counts_[kCompound] : 0);
        if (n) out += (out.empty() ? "" : ", ") + counted(n, kCounted[k][0], kCounted[k][1]);
    }
    return out;
}

void CxxExpansion::heading() {
    const std::string said = counts();
    std::string head = "// " + name_ + (said.empty() ? ": nothing to write out" : " written out") + ", as " + by_ + " reads it" + (said.empty() ? "" : ": " + said) + ".\n";
    if (compiled_ > 0) head += "// It compiles again" + (left_ ? ", with " + counted(left_, "place", "places") + " left as in the source" : std::string()) + ".\n";
    else head += compiled_ ? "// Being compiled, to check it.\n" : "// It could not be compiled again, to check it.\n";
    if (facts_.dependent) head += "// " + counted(facts_.dependent, "range loop", "range loops") + " in templates left as in the source: what they become depends on the type.\n";
    if (!facts_.note.empty()) head += "// " + facts_.note + "\n";
    head += "\n";
    text_ = head + body_;
    lines_.assign(static_cast<size_t>(std::ranges::count(head, '\n')), 0);
    lines_.insert(lines_.end(), body_lines_.begin(), body_lines_.end());
}

void CxxExpansion::compiled(bool yes) {
    compiled_ = yes;
    heading();
}

bool CxxExpansion::retreat(const std::vector<std::pair<u32, u32>>& errors) {
    if (things_.empty()) return false;
    ++rounds_;
    const size_t head = text_.size() - body_.size();
    std::set<Thing> back;
    auto whole = [&](u32 from, u32 to) {  // (all that is written in a piece of the source)
        const size_t had = back.size();
        for (size_t i = 0; i < body_.size(); ++i)
            if (whose_[i] && from <= place_[i] && place_[i] < to) back.insert(things_[whose_[i] - 1]);
        return back.size() > had;
    };
    std::vector<u32> others;  // (the places of the errors no one thing on their line is told by)
    for (const auto& [line, col] : errors) {
        size_t at = 0;
        for (u32 l = 1; l < line && at != std::string::npos; ++l) at = text_.find('\n', at) == std::string::npos ? std::string::npos : text_.find('\n', at) + 1;
        if (at == std::string::npos || at < head || at - head >= body_.size()) continue;
        at -= head;
        const size_t nl = std::min(body_.find('\n', at), body_.size() - 1), i = std::min(at + (col ? col - 1 : 0), nl);
        // What it was written for, else the nearest on its line, before it first.
        u32 who = whose_[i];
        for (size_t k = i; !who && k-- > at;) who = whose_[k];
        for (size_t k = i; !who && ++k <= nl;) who = whose_[k];
        if (who && rounds_ < 8) back.insert(things_[who - 1]);
        else others.push_back(place_[i]);
    }
    // (One error leads to others after it, so those that name a thing go
    // first. Then all that is in a statement, and in a declaration.)
    const bool told = !back.empty();
    for (const u32 place : told ? std::vector<u32>() : others) {
        const std::vector<SourceCode::Token>& tokens = source_->code.tokens();
        const u32 t = source_->code.token_from(place);
        const CxxShape::Statement* const st = rounds_ < 10 ? source_->shape.statement_at(t, true) : nullptr;
        if (st && whole(tokens[st->from].at, tokens[st->to - 1].to)) continue;
        const u32 declaration = source_->shape.declaration_at(t);
        if (declaration == kNone) continue;
        u32 to = declaration;
        while (to < tokens.size() && (tokens[to].at <= place || source_->shape.declaration_at(to) == declaration)) ++to;
        whole(tokens[declaration].at, to < tokens.size() ? tokens[to].at : ~0u);
    }
    if (back.empty() || rounds_ > 12) whole(0, ~0u);
    if (back.empty()) return false;
    for (const Thing& t : back) {
        u8& st = state_[t];
        // Its types in full first, where that is another text (a lambda, also
        // `constexpr`), then with none named, and then not at all.
        auto differs = [](const CxxType& a) { return !a.full.empty() && !a.name.empty() && a.full != a.name; };
        bool full = false;
        switch (t.kind) {
            case kLambda: {
                const CxxFacts::Lambda& l = facts_.lambdas[t.index];
                full = l.is_constexpr || differs(l.result) || std::ranges::any_of(l.captures, [&](const CxxFacts::Capture& c) { return differs(c.type); });
                break;
            }
            case kLoop: {
                const CxxFacts::Loop& l = facts_.loops[t.index];
                full = differs(l.range) || differs(l.begin) || differs(l.end) || differs(l.item) || differs(l.converts);
                break;
            }
            case kConversion: full = differs(facts_.conversions[t.index].type); break;
            case kCompound: full = differs(facts_.compounds[t.index].type) || differs(facts_.compounds[t.index].worked); break;
            case kTemporary: full = differs(facts_.temporaries[t.index].type); break;
        }
        const bool unnamed = t.kind == kLambda || t.kind == kLoop || t.kind == kTemporary;
        if (!told || rounds_ >= 8) st = kLeft;
        else if (st == kNames && full) st = kFull;
        else st = st < kUnnamed && unnamed ? kUnnamed : kLeft;
    }
    make();
    return true;
}

// ---------------------------------------------------------------- the order things happen in

bool cxx_can_name(const std::vector<CxxStep>& steps) {
    constexpr u32 kNo = ~0u;
    auto above = [&](u32 n, u32 of) {  // (whether one is around another, or it)
        while (n != kNo && n != of) n = steps[n].parent;
        return n == of;
    };
    bool any = false;
    for (u32 t = 0; t < steps.size(); ++t) {
        if (!steps[t].temporary) continue;
        any = true;
        // What only perhaps happens, or happens again.
        for (u32 n = t; steps[n].parent != kNo; n = steps[n].parent)
            if (steps[steps[n].parent].order == CxxStep::kPerhaps && steps[n].nth > 0) return false;
        for (u32 n = 0; n < steps.size(); ++n) {
            if (n == t || !(steps[n].acts || steps[n].temporary) || above(t, n) || above(n, t)) continue;
            // Another thing done, that this is not a part of: where their ways part, which comes first?
            u32 a = n, b = t;
            std::vector<u32> up;
            for (u32 k = t; k != kNo; k = steps[k].parent) up.push_back(k);
            while (steps[a].parent != kNo && std::ranges::find(up, steps[a].parent) == up.end()) a = steps[a].parent;
            const u32 fork = steps[a].parent;
            if (fork == kNo) continue;
            while (steps[b].parent != fork) b = steps[b].parent;
            // (One that is named too, or inside one that is, is done where it is in the source.)
            bool named = false;
            for (u32 k = n; k != fork; k = steps[k].parent) named |= steps[k].temporary;
            const bool before = steps[a].nth < steps[b].nth;
            switch (steps[fork].order) {
                case CxxStep::kAny: break;
                case CxxStep::kCall:
                    if (steps[a].nth == 0 && !named) return false;
                    break;
                case CxxStep::kLeftFirst:
                    if (before && !named) return false;
                    break;
                case CxxStep::kRightFirst:
                    if (before ? named : !named) return false;
                    break;
                case CxxStep::kPerhaps:
                    if (before && !named) return false;
                    break;
            }
        }
    }
    return any;
}

// ---------------------------------------------------------------- the compilers

namespace {

struct Added {
    int order;
    std::unique_ptr<const CxxReader> reader;
};
std::vector<Added>& added() {
    static std::vector<Added> list;
    return list;
}

}  // namespace

CxxReaderAdded::CxxReaderAdded(int order, CxxReader r) {
    std::vector<Added>& list = added();
    list.insert(std::ranges::upper_bound(list, order, {}, &Added::order), {order, std::make_unique<const CxxReader>(std::move(r))});
}

const std::vector<const CxxReader*>& cxx_readers() {
    static const std::vector<const CxxReader*> list = [] {
        std::vector<const CxxReader*> all;
        for (const Added& a : added()) all.push_back(a.reader.get());
        return all;
    }();
    return list;
}

std::vector<std::string> cxx_check_command(const CxxReader& by, std::vector<std::string> compile, const std::string& path, const std::string& file) {
    // (Its name in the command: as it is, or from the folder it is run in.)
    const std::string leaf(path_base(path));
    size_t named = 0;
    for (size_t i = 1; i < compile.size(); ++i)
        if (compile[i] == path || (!compile[i].starts_with('-') && path_base(compile[i]) == leaf && path.ends_with(compile[i].substr(compile[i].find_first_not_of("./") == std::string::npos ? 0 : compile[i].find_first_not_of("./"))))) named = i;
    if (named) compile[named] = file;
    else compile.push_back(file);
    // (Its own folder still searched for its "" headers, and no warning made an error.)
    std::vector<std::string> with{"-iquote", std::string(path_dir(path)), "-fsyntax-only", "-w"};
    with.insert(with.end(), by.errors.begin(), by.errors.end());
    compile.insert(compile.begin() + 1, with.begin(), with.end());
    std::erase_if(compile, [](const std::string& w) { return w == "-c" || w == "-Werror" || w.starts_with("-Werror=") || w == "-pedantic-errors"; });
    return compile;
}

std::vector<std::pair<u32, u32>> cxx_error_places(std::string_view output, std::string_view file) {
    std::vector<std::pair<u32, u32>> out;
    for (size_t at = 0; at < output.size();) {
        const size_t nl = std::min(output.find('\n', at), output.size());
        std::string_view l = output.substr(at, nl - at);
        at = nl + 1;
        // (FILE:LINE:COL: error: ..., and "fatal error:"; not a source line it quotes.)
        const size_t error = l.find("error: ");
        if (error == std::string_view::npos || l.starts_with(' ') || !(l.substr(0, error).ends_with(": ") || l.substr(0, error).ends_with(": fatal "))) continue;
        std::pair<u32, u32> place{0, 0};
        if (l.starts_with(file) && l.substr(file.size(), 1) == ":") {
            l.remove_prefix(file.size() + 1);
            for (u32* n : {&place.first, &place.second}) {
                size_t k = 0;
                for (; k < l.size() && k < 9 && l[k] >= '0' && l[k] <= '9'; ++k) *n = *n * 10 + static_cast<u32>(l[k] - '0');
                l.remove_prefix(std::min(k + 1, l.size()));
            }
        }
        out.push_back(place);
    }
    return out;
}

}  // namespace blit
