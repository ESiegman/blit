// libabigail as a checker (binabi.hpp): abidw writes a library's functions
// and types down as XML ("abixml"), abidiff compares two of those. Its
// report is prose, indented by what is in what, one block to each thing
// that changed ("leaf" changes: a type is reported once, with the functions
// it reaches, not once for each of them). It says "potentially
// incompatible" of the whole alone, so what each kind of line does to a
// program already built is decided here, by the table kJudged.
#include <algorithm>
#include <cstdlib>
#include <utility>

#include "binabi.hpp"
#include "entities.hpp"
#include "strutil.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

// A line of a change, by the words in it: what it does to a program that
// was built before it. The first that fits; one that none does may break.
struct Judged {
    std::string_view words;
    AbiVerdict verdict;
};
constexpr Judged kJudged[] = {
    {"offset changed from", AbiVerdict::kBreaks},              // a field moved, or a virtual function's place
    {"ABI incompatible change to the vtable", AbiVerdict::kBreaks},
    {"vtable was removed", AbiVerdict::kBreaks},
    {"vtable was added", AbiVerdict::kBreaks},
    {"size of symbol changed", AbiVerdict::kBreaks},           // (a program copies a variable into itself at the size it had)
    {"from value '", AbiVerdict::kBreaks},                     // an enumerator's
    {"' was added", AbiVerdict::kBreaks},                      // a parameter
    {"' was removed", AbiVerdict::kBreaks},
    {"type size changed from 0 to", AbiVerdict::kMayBreak},    // (nothing returned before: something nobody reads now)
    {"symbol name changed", AbiVerdict::kBreaks},
    {"mangled name changed", AbiVerdict::kBreaks},
    {"access changed", AbiVerdict::kHarmless},
    {"inline", AbiVerdict::kHarmless},
    {"alignment", AbiVerdict::kMayBreak},
};

struct Line {
    size_t indent = 0;
    std::string_view text;
};

bool real(std::string_view type) { return type == "float" || type == "double" || type == "long double"; }

// "'int depth', at offset 64 (in bits) at shape.h:14:1    {symbol}" without its place and symbol.
std::string bare(std::string_view s) {
    if (const size_t at = s.rfind("    {"); at != std::string_view::npos && s.ends_with('}')) s = s.substr(0, at);
    // (" at FILE:LINE:COLUMN" at its end, or before a comma or a colon.)
    std::string out(s);
    for (size_t at = out.find(" at "); at != std::string::npos; at = out.find(" at ", at + 1)) {
        size_t end = at + 4;
        while (end < out.size() && out[end] != ' ' && out[end] != ',') ++end;
        std::string_view place(out.data() + at + 4, end - at - 4);
        const bool colon = place.ends_with(':') && end == out.size();
        if (colon) place.remove_suffix(1);
        const size_t c = place.rfind(':'), l = c == std::string_view::npos || c == 0 ? c : place.rfind(':', c - 1);
        const auto digits = [](std::string_view d) { return !d.empty() && std::ranges::all_of(d, [](char x) { return x >= '0' && x <= '9'; }); };
        if (l == std::string_view::npos || !digits(place.substr(c + 1)) || !digits(place.substr(l + 1, c - l - 1))) continue;
        out.erase(at, end - at - (colon ? 1 : 0));
        --at;
    }
    return out;
}

// The place itself: "shape.cpp" and 12 ("": it says none).
AbiPlace place_in(std::string_view s) {
    const std::string without = bare(s);
    const size_t end = str_trim_right(s, ":").rfind(" has some ");
    if (without.size() == s.size()) return {};
    s = s.substr(0, end);
    const std::string_view at = str_trim_right(s.substr(s.rfind(" at ") + 4), ":");
    const size_t c = at.rfind(':'), l = c == std::string_view::npos || c == 0 ? c : at.rfind(':', c - 1);
    if (l == std::string_view::npos) return {};
    return {std::string(at.substr(0, l)), static_cast<u32>(std::strtoul(std::string(at.substr(l + 1, c - l - 1)).c_str(), nullptr, 10))};
}

// What is between the first pair of quotes ("" none).
std::string_view quoted(std::string_view s) {
    const size_t a = s.find('\'');
    const size_t b = a == std::string_view::npos ? a : s.find('\'', a + 1);
    return b == std::string_view::npos ? std::string_view() : s.substr(a + 1, b - a - 1);
}

class Reader {
public:
    Reader(std::string_view text, AbiReport* out) : r_(out) {
        for (std::string_view l : str_split(text, '\n')) {
            l = str_trim_right(l);
            const size_t indent = l.find_first_not_of(' ');
            if (indent != std::string_view::npos) lines_.push_back({indent, l.substr(indent)});
        }
    }

    bool read(std::string* why) {
        // (A report is empty when nothing differs.)
        bool summed = lines_.empty();
        AbiChange::What what = AbiChange::kFunction;
        for (size_t i = 0; i < lines_.size();) {
            const Line& l = lines_[i];
            size_t end = i + 1;
            while (end < lines_.size() && lines_[end].indent > l.indent) ++end;
            if (l.text.find("changes summary:") != std::string_view::npos) {
                summed = true;
            } else if (l.text.starts_with("architecture changed from")) {
                r_->notes.push_back(bare(l.text));
            } else if (l.indent == 0 && l.text.starts_with('\'') && l.text.ends_with("changed:")) {
                type_block(l.text, i + 1, end);
                i = end;
                continue;
            } else if (l.text.starts_with("[D] ") || l.text.starts_with("[A] ") || l.text.starts_with("[C] ")) {
                symbol_block(what, l.text, i + 1, end);
                i = end;
                continue;
            } else if (l.indent == 0 && l.text.ends_with(':')) {
                // ("2 Removed functions:", "1 Removed variable symbol not referenced by debug info:")
                what = l.text.find("ariable") != std::string_view::npos ? AbiChange::kVariable : AbiChange::kFunction;
            }
            ++i;
        }
        if (!summed) return *why = "abidiff's report is not one blit reads: " + std::string(lines_.front().text.substr(0, 120)), false;
        return true;
    }

private:
    static void worse(AbiChange& c, AbiVerdict v) { c.verdict = std::min(c.verdict, v); }

    void symbol_block(AbiChange::What what, std::string_view head, size_t from, size_t to) {
        const char mark = head[1];
        head.remove_prefix(4);
        AbiChange c;
        c.what = what;
        c.how = mark == 'D' ? AbiChange::kRemoved : mark == 'A' ? AbiChange::kAdded : AbiChange::kChanged;
        c.verdict = mark == 'D' ? AbiVerdict::kBreaks : AbiVerdict::kHarmless;
        if (const size_t at = head.rfind('{'); at != std::string_view::npos && head.ends_with('}')) c.symbol = head.substr(at + 1, head.size() - at - 2);
        c.name = quoted(head);
        if (c.name.empty()) c.name = head.substr(0, head.find("    {"));  // (a symbol debug information does not know: its name alone)
        if (c.symbol.empty() && c.name.find_first_of(" (") == std::string::npos) c.symbol = c.name;
        for (const std::string_view word : {"function ", "method "})
            if (c.name.starts_with(word)) c.name.erase(0, word.size());
        // ("foo@@LIBFOO_1.2, aliases bar": the symbol's version is not its name.)
        if (const size_t at = c.symbol.find_first_of("@,"); at != std::string::npos) c.symbol.resize(at);
        if (mark == 'C') c.now = place_in(head), details(&c, from, to, true);
        r_->changes.push_back(std::move(c));
    }

    void type_block(std::string_view head, size_t from, size_t to) {
        // ("'struct Point at shape.h:5:1' changed:")
        const std::string name(bare(quoted(head)));
        AbiChange& c = abi_change_of(r_, AbiChange::kType, name, {});
        c.name = name;
        details(&c, from, to, false);
    }

    // The lines of a change, each with what it is of ("parameter 2: type
    // size changed from 4 bytes to 8 bytes"), and what they do.
    void details(AbiChange* c, size_t from, size_t to, bool of_function) {
        std::vector<std::pair<size_t, std::string>> in;  // (what the lines further in are of, by its indentation)
        size_t before = c->details.size();
        const auto say = [&](std::string text, AbiVerdict v) {
            std::string of;
            for (const auto& [_, w] : in)
                if (!w.empty()) of = w;
            text = abi_in_bytes(text);
            // ("the vtable offset of method virtual double Shape::area() const changed from 2 to 3")
            static constexpr std::string_view kPlace = "the vtable offset of method ";
            if (text.starts_with(kPlace)) text = of_function && text.find(" changed from ") != std::string::npos ? "its place in the vtable" + text.substr(text.rfind(" changed from ")) : "the place in the vtable of " + text.substr(kPlace.size());
            if (const size_t m = text.find("'method "); m != std::string::npos) text.erase(m + 1, 7);
            if (!of.empty()) text = of + ": " + text;
            if (std::ranges::find(c->details, text) == c->details.end()) c->details.push_back(std::move(text));
            worse(*c, v);
        };
        for (size_t i = from; i < to; ++i) {
            const Line l = lines_[i];
            while (!in.empty() && in.back().first >= l.indent) in.pop_back();
            size_t end = i + 1;
            while (end < to && lines_[end].indent > l.indent) ++end;
            const std::string_view t = l.text;
            if (t.ends_with("impacted interface:") || t.ends_with("impacted interfaces:")) {
                for (size_t k = i + 1; k < end; ++k) {
                    std::string user = bare(lines_[k].text);
                    for (const std::string_view word : {"function ", "method "})
                        if (user.starts_with(word)) user.erase(0, word.size());
                    if (c->what == AbiChange::kType && std::ranges::find(c->users, user) == c->users.end()) c->users.push_back(std::move(user));
                }
                i = end - 1;
            } else if (t.starts_with("details ") || t.ends_with("hasn't changed") || t.starts_with("array type size changed") || t.starts_with("there are ") || t == "type of variable changed:") {
                // (said elsewhere, or with a unit of its own)
            } else if (const bool gone = t.find("deletion") != std::string_view::npos; end > i + 1 && (gone || t.find("insertion") != std::string_view::npos)) {
                const bool member = t.find("member function") != std::string_view::npos, value = t.find("enumerator") != std::string_view::npos;
                for (size_t k = i + 1; k < end; ++k) {
                    if (lines_[k].indent != lines_[i + 1].indent) continue;
                    const std::string item = bare(lines_[k].text);
                    const bool isvirtual = item.find(" virtual ") != std::string::npos;
                    // (A virtual function put among the others moves them: that is said of each it moves. Last, it is in no older class made from this one.)
                    const AbiVerdict v = gone ? value ? AbiVerdict::kMayBreak : member && !isvirtual ? AbiVerdict::kHarmless : AbiVerdict::kBreaks
                                              : value || (member && !isvirtual) ? AbiVerdict::kHarmless : t.find("base class") != std::string_view::npos ? AbiVerdict::kBreaks : AbiVerdict::kMayBreak;
                    say((gone ? "removed " : "added ") + item, v);
                }
                i = end - 1;
            } else if (end > i + 1 && t.ends_with(':') && t.find(" changed from") == std::string_view::npos) {
                std::string of;
                if (t.starts_with("parameter ")) of = t.substr(0, t.find(' ', 10));
                else if (t.starts_with("return type")) of = "return type";
                else if (const size_t at = t.find("' of '"); t.starts_with("type '") && at != std::string_view::npos) of = quoted(t.substr(at + 5));
                else if (t.starts_with("'") && t.find("' has some") != std::string_view::npos) of = "";
                // A type given by value: its own change is this function's too, and the type's.
                const std::string_view type = quoted(t);
                if (of_function && t.starts_with("parameter ") && t.find("' changed") != std::string_view::npos && abi_bare_type(type).size() != type.size() && !type.starts_with("typedef ")) of += " (" + std::string(type) + ")";
                in.emplace_back(l.indent, std::move(of));
            } else if (t.starts_with("note that ")) {
                worse(*c, judge(l, from, of_function));  // (of the line before it)
            } else {
                say(bare(t), judge(l, from, of_function));
            }
        }
        // A type said to have changed with nothing more: it is reported where it is used.
        if (c->details.size() == before && c->what == AbiChange::kType) worse(*c, before ? AbiVerdict::kHarmless : AbiVerdict::kMayBreak);
    }

    AbiVerdict judge(const Line& l, size_t from, bool of_function) const {
        const std::string_view t = l.text;
        for (const Judged& j : kJudged)
            if (t.find(j.words) != std::string_view::npos) return j.verdict;
        if (t.starts_with("type size changed from")) {
            // A whole type's: what it holds is where it was, and who makes one
            // makes it too small (its fields that moved are said apart). In
            // one, or given by value, what is after it has moved.
            return !of_function && l.indent == lines_[from].indent ? AbiVerdict::kMayBreak : t.ends_with("to 0 (in bits)") ? AbiVerdict::kMayBreak : AbiVerdict::kBreaks;
        }
        if (t.starts_with("type name changed from '")) {
            const std::string_view was = quoted(t), rest = t.substr(std::min(t.size(), t.find(was) + was.size() + 1));
            if (real(was) != real(quoted(rest)) && was != "void" && quoted(rest) != "void") return AbiVerdict::kBreaks;  // (read as another kind of number)
        }
        return AbiVerdict::kMayBreak;
    }

    std::vector<Line> lines_;
    AbiReport* r_;
};

// The types a function's own lines told of ("parameter 1 (struct Options)")
// where the type's block says "details were reported earlier".
void share(AbiReport* r) {
    for (AbiChange& t : r->changes) {
        if (t.what != AbiChange::kType || !t.details.empty()) continue;
        const std::string mark = " (" + t.name + "): ";
        for (const AbiChange& f : r->changes) {
            if (f.what == AbiChange::kType) continue;
            for (const std::string& d : f.details)
                if (const size_t at = d.find(mark); at != std::string::npos) {
                    std::string text = d.substr(at + mark.size());
                    if (std::ranges::find(t.details, text) == t.details.end()) t.details.push_back(std::move(text));
                    t.verdict = std::min(t.verdict, f.verdict);
                    if (std::ranges::find(t.users, f.name) == t.users.end()) t.users.push_back(f.name);
                }
        }
        if (t.details.empty()) t.details.push_back("changed in a type it holds");
    }
}

bool read_report(std::string_view text, AbiReport* out, std::string* why) {
    Reader r(text, out);
    if (!r.read(why)) return false;
    share(out);
    return true;
}

// ---------------------------------------------------------------- abixml

// An attribute of an element's text ("" none). Its quotes are single ones.
std::string attribute(std::string_view tag, std::string_view name) {
    for (size_t at = tag.find(name); at != std::string_view::npos; at = tag.find(name, at + 1)) {
        const size_t q = at + name.size();
        if (at == 0 || tag[at - 1] != ' ' || !tag.substr(q).starts_with("='")) continue;
        const size_t end = tag.find('\'', q + 2);
        return end == std::string_view::npos ? std::string() : entities_read(tag.substr(q + 2, end - q - 2));
    }
    return {};
}

// (Read tag by tag: a large library's is hundreds of megabytes, and a tree
// of it would be several times that.)
void read_places(std::string_view xml, AbiPlaces* out) {
    std::vector<std::string> scope;       // the namespaces and classes around, whole names
    std::vector<std::string_view> open;   // the elements that made one
    std::string folder;
    const auto place = [&](std::string_view tag) {
        AbiPlace p;
        p.file = attribute(tag, "filepath");
        if (!p.file.empty() && p.file[0] != '/' && !folder.empty()) p.file = folder + "/" + p.file;
        p.line = static_cast<u32>(std::strtoul(attribute(tag, "line").c_str(), nullptr, 10));
        return p;
    };
    for (size_t at = xml.find('<'); at != std::string_view::npos; at = xml.find('<', at)) {
        const size_t end = xml.find('>', at);  // (one in a name is written &gt;)
        if (end == std::string_view::npos) return;
        const std::string_view tag = xml.substr(at + 1, end - at - 1);
        at = end + 1;
        if (tag.starts_with('/')) {
            if (!open.empty() && open.back() == tag.substr(1)) open.pop_back(), scope.pop_back();
            continue;
        }
        const std::string_view kind = tag.substr(0, tag.find_first_of(" /"));
        if (kind == "abi-instr") {
            folder = attribute(tag, "comp-dir-path");
            if (folder == ".") folder.clear();  // (built with its folder left out: from the project's)
        } else if (kind == "function-decl" || kind == "var-decl") {
            std::string symbol = attribute(tag, "elf-symbol-id");
            if (symbol.empty()) symbol = attribute(tag, "mangled-name");
            if (symbol.empty()) continue;
            if (const size_t v = symbol.find('@'); v != std::string::npos) symbol.resize(v);
            if (AbiPlace p = place(tag); !p.file.empty()) out->symbols.try_emplace(std::move(symbol), std::move(p));
        } else if (kind == "class-decl" || kind == "union-decl" || kind == "enum-decl" || kind == "typedef-decl" || kind == "namespace-decl") {
            const std::string name = (scope.empty() ? "" : scope.back() + "::") + attribute(tag, "name");
            if (kind != "namespace-decl" && attribute(tag, "is-declaration-only") != "yes")
                if (AbiPlace p = place(tag); !p.file.empty()) out->types.try_emplace(name, std::move(p));
            if (!tag.ends_with('/')) scope.push_back(name), open.push_back(kind);
        }
    }
}

}  // namespace

AbiChecker abi_libabigail() {
    return {.name = "libabigail",
            .programs = {"abidw", "abidiff"},
            .install = "apt install abigail-tools, or dnf install libabigail",
            .wants_debug = false,
            .dump = [](const std::string& file, const std::string& out) { return std::vector<std::string>{"abidw", "--out-file", out, file}; },
            .compare = [](const std::string& was, const std::string& now, const std::string&) {
                return std::vector<std::string>{"abidiff", "--leaf-changes-only", "--impacted-interfaces", "--no-show-relative-offset-changes", was, now};
            },
            .says = true,
            .worked = [](int status) { return status >= 0 && status < 128 && !(status & 3); },  // (1 an error, 2 its arguments; 4 changed, 8 incompatible)
            .read = read_report,
            .places = read_places};
}

}  // namespace blit
