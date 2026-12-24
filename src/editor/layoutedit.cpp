#include "layoutedit.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "codetokens.hpp"
#include "debuginfo.hpp"

namespace blit {

// ---------------------------------------------------------------- as the compiler laid it out

bool layout_struct(const DebugInfo& info, const LayoutText& text, const std::string& path, LayoutStruct* out, std::string* why) {
    const auto same = [](std::string_view a, std::string_view b) {
        if (a.size() < b.size()) std::swap(a, b);
        return !b.empty() && a.ends_with(b) && (a.size() == b.size() || b.front() == '/' || a[a.size() - b.size() - 1] == '/');
    };
    const DebugType* t = nullptr;
    for (const DebugType& x : info.types())
        if ((x.kind == DebugType::kStruct || x.kind == DebugType::kClass) && !x.declared && x.size && same(info.path(x.unit, x.file), path) && x.line >= text.line &&
            x.line <= text.line + 1 && (!t || x.line < t->line))
            t = &x;
    // (typedef struct {...} S: the compiler has it by its first line.)
    if (!t)
        for (const DebugType& x : info.types())
            if (!x.declared && x.kind == DebugType::kTypedef && std::ranges::contains(text.names, std::string(code_last_word(x.name))))
                if (const DebugType* of = info.type_at(x.entry); of && of->size && same(info.path(of->unit, of->file), path)) t = of;
    if (!t) return *why = "the compiler says nothing of " + text.name + (info.types().empty() ? ": it wrote no debug information" : " when it compiles this file"), false;
    out->name = text.name, out->size = t->size, out->align = info.align_of(*t);
    const std::vector<DebugMember> members = info.members(*t);
    size_t next = 0;
    bool first = true;
    std::vector<bool> read(members.size(), false);
    const auto named = [&](const std::string& n) {
        for (size_t m = 0; m < members.size(); ++m)
            if (members[m].kind == DebugMember::kMember && members[m].name == n) return m;
        return members.size();
    };
    for (const LayoutDecl& d : text.decls) {
        LayoutField f;
        f.part = d.part;
        u64 end = 0;
        const auto take = [&](const DebugMember& m) {
            const u64 size = m.bits ? (m.bit + m.bits + 7) / 8 : m.size;
            f.at = end ? std::min(f.at, m.at) : m.at;
            end = std::max(end, m.at + size);
            f.align = std::max(f.align, info.align_at(m.of));
        };
        if (d.nameless) {
            // (The next of the compiler's that has no name either.)
            while (next < members.size() && !(members[next].kind == DebugMember::kMember && (members[next].name.empty() || members[next].name[0] == '(' || members[next].name[0] == '<'))) ++next;
            if (next == members.size()) return *why = "a union in " + text.name + " is not in what the compiler says of it", false;
            read[next] = true;
            take(members[next++]);
        }
        for (const LayoutDeclarator& n : d.names) {
            const size_t m = named(n.name);
            if (m == members.size()) return *why = n.name + " is not in what the compiler says of " + text.name, false;
            read[m] = true;
            take(members[m]);
            f.names.push_back(n.name);
        }
        f.size = end - f.at;
        if (d.bits) {  // (their whole unit: what is after them does not move into it)
            f.at = f.at / f.align * f.align;
            f.size = (end - f.at + f.align - 1) / f.align * f.align;
        }
        if (std::exchange(first, false)) out->start = f.at;
        out->fields.push_back(std::move(f));
    }
    // One the text was not read for would be lost: a macro's, say.
    for (size_t m = 0; m < members.size(); ++m)
        if (members[m].kind == DebugMember::kMember && !read[m] && !members[m].name.starts_with("_vptr"))
            return *why = (members[m].name.empty() ? "a union with no name" : members[m].name) + " is in what the compiler says of " + text.name + ", and not in what is written there", false;
    if (!text.derived && !out->fields.empty() && out->start && std::ranges::none_of(members, [](const DebugMember& m) { return m.kind == DebugMember::kBase || m.name.starts_with("_vptr"); })) out->start = 0;
    layout_aligned(out);
    return true;
}

// ---------------------------------------------------------------- the edits

namespace {

// Types whose values can't be copied out of one place into another.
constexpr std::string_view kUncopied[] = {"unique_ptr", "atomic", "_Atomic", "atomic_int", "atomic_bool", "atomic_flag", "mutex", "shared_mutex", "thread", "jthread", "condition_variable"};
// What the new type has: a field so called would be in its way.
constexpr std::string_view kItsOwn[] = {"size", "empty", "clear", "reserve", "resize", "push_back", "pop_back", "get", "set"};
// Of a vector's, what it has too.
constexpr std::string_view kSame[] = {"size", "empty", "clear", "reserve", "push_back", "pop_back", "resize"};

class Changer {
public:
    Changer(const std::vector<LayoutSource>& files, const LayoutText& text, const LayoutCode& code, const DataLayout& to, LayoutChange* out)
        : files_(files), text_(text), code_(code), to_(to), out_(*out) {}

    void run() {
        if (to_.kind == DataLayout::kWritten) return refuse("it is laid out so now");
        if (text_.templated) return refuse(text_.name + " is a template");
        if (text_.conditional) return refuse("an #if is among its fields");
        if (!code_.others.empty()) return refuse(code_.others[0]);
        if (to_.kind == DataLayout::kSplit || to_.kind == DataLayout::kArrays) taken_apart();
        else reordered();
        if (!out_.why.empty()) out_.files.clear(), out_.left.clear(), out_.stay.clear(), out_.type.clear();
        for (auto& [file, edits] : out_.files) {
            std::ranges::stable_sort(edits, [](const PlanEdit& a, const PlanEdit& b) { return std::pair(a.start, a.end) < std::pair(b.start, b.end); });
            edits.erase(std::ranges::unique(edits).begin(), edits.end());
        }
        const auto by_place = [](const LayoutPlace& a, const LayoutPlace& b) { return std::pair(a.file, a.at) < std::pair(b.file, b.at); };
        std::ranges::sort(out_.left, by_place);
        std::ranges::sort(out_.stay, by_place);
        out_.left.erase(std::ranges::unique(out_.left, [](const LayoutPlace& a, const LayoutPlace& b) { return a.file == b.file && a.at == b.at; }).begin(), out_.left.end());
    }

private:
    void refuse(std::string why) {
        if (out_.why.empty()) out_.why = std::move(why);
    }
    void refuse(const LayoutPlace& p) {
        const std::string& path = files_[p.file].path;
        refuse(p.why + " (" + path.substr(path.rfind('/') + 1) + ":" + std::to_string(layout_line_of(files_[p.file].text, p.at)) + ")");
    }
    std::string cut(size_t file, SigRange r) const { return files_[file].text.substr(r.a, r.b - r.a); }
    void edit(size_t file, u64 a, u64 b, std::string text) { out_.files[file].push_back({a, b, std::move(text), 0}); }
    void left(size_t file, u64 at, std::string why) { out_.left.push_back({file, at, std::move(why)}); }

    // ---- The fields in another order.

    // `char* name[4];`, whatever is between a type, the name and what comes after it.
    static std::string declaration(const std::string& type, const LayoutDeclarator& n, const std::string& count, const std::string& value) {
        std::string out = type;
        if (n.before.starts_with('(')) out += " " + n.before;  // void (*done)(int)
        else out += n.before + " ";
        return out + n.name + count + n.after + value + ";";
    }
    static std::string written(const LayoutDecl& d) {  // (one name of several)
        const LayoutDeclarator& n = d.names[0];
        return declaration(d.type, n, "", n.value.starts_with('=') ? " " + n.value : n.value);
    }

    void reordered() {
        if (!code_.order.empty()) return refuse(code_.order[0]);
        const std::vector<size_t>& order = to_.groups[0].fields;
        const std::vector<LayoutDecl>& d = text_.decls;
        const std::string& text = files_[text_.file].text;
        const bool lines = std::ranges::none_of(d, [](const LayoutDecl& x) { return x.lines.empty(); });
        const auto range = [&](size_t i) { return lines ? d[i].lines : d[i].code; };
        // Each part's places hold what is there now; a declaration whose
        // names part company is written out as several, in the last place.
        std::map<u32, std::vector<size_t>> places;  // (a part's: the first field of each declaration)
        for (size_t i = 0; i < d.size(); ++i)
            if (!i || d[i].statement != d[i - 1].statement) places[d[i].part].push_back(i);
        std::set<u32> begun;
        for (const auto& [part, own] : places) {
            std::vector<std::string> units;
            for (size_t n = 0; n < order.size();) {
                const LayoutDecl& f = d[order[n]];
                if (f.part != part) {
                    ++n;
                    continue;
                }
                size_t first = order[n], count = 0;
                while (first && d[first - 1].statement == f.statement) --first;
                while (first + count < d.size() && d[first + count].statement == f.statement) ++count;
                bool whole = first == order[n];
                for (size_t k = 0; k < count && whole; ++k) whole = n + k < order.size() && order[n + k] == first + k;
                if (whole) {
                    units.push_back(text.substr(range(first).a, range(first).b - range(first).a));
                    n += count;
                    continue;
                }
                std::string one = written(f);
                if (lines) {
                    std::string indent;
                    for (u64 at = text.rfind('\n', f.code.a) + 1; at < f.code.a; ++at) indent += text[at];
                    const bool says = begun.insert(f.statement).second;  // (its comments go with the first)
                    one = (says ? text.substr(f.lines.a, f.code.a - f.lines.a) : indent) + one + (says ? text.substr(f.code.b, f.lines.b - f.code.b) : "\n");
                }
                units.push_back(std::move(one));
                ++n;
            }
            for (size_t p = 0; p < own.size(); ++p) {
                std::string now = p < units.size() ? units[p] : std::string();
                if (p + 1 == own.size())
                    for (size_t u = own.size(); u < units.size(); ++u) now += (lines ? "" : " ") + units[u];
                const SigRange r = range(own[p]);
                if (now != text.substr(r.a, r.b - r.a)) edit(text_.file, r.a, r.b, std::move(now));
            }
        }
        // Values that go by their places.
        std::vector<std::pair<size_t, const LayoutDeclarator*>> was, now;  // (a union with no name: null)
        const auto flat = [&](size_t i, auto* to) {
            for (const LayoutDeclarator& n : d[i].names) to->emplace_back(i, &n);
            if (d[i].nameless) to->emplace_back(i, nullptr);
        };
        for (size_t i = 0; i < d.size(); ++i) flat(i, &was);
        for (const size_t i : order) flat(i, &now);
        for (const LayoutInit& n : code_.inits) {
            if (!text_.c && (text_.constructed || text_.hidden)) break;  // (its constructor's, not the fields')
            const LayoutPlace at{n.file, n.braces.a, ""};
            const auto no = [&](const char* why) { refuse({at.file, at.at, why}); };
            const bool c = files_[n.file].path.ends_with(".c") || text_.c;
            const auto names = static_cast<size_t>(std::ranges::count_if(n.names, [](const std::string& x) { return !x.empty(); }));
            if (names == n.values.size()) {
                if (c) continue;
                // (C++ wants them in the fields' order.)
                std::vector<size_t> by(n.values.size());
                for (size_t i = 0; i < by.size(); ++i) by[i] = i;
                std::ranges::stable_sort(by, [&](size_t x, size_t y) {
                    const auto place = [&](size_t v) { return std::ranges::find_if(now, [&](const auto& f) { return f.second && f.second->name == n.names[v]; }) - now.begin(); };
                    return place(x) < place(y);
                });
                for (size_t i = 0; i < by.size(); ++i)
                    if (by[i] != i) edit(n.file, n.values[i].a, n.values[i].b, cut(n.file, n.values[by[i]]));
                continue;
            }
            if (names) return no("some of its values have names and others go by their places");
            if (text_.derived) return no("values in braces, some of them its base's");
            if (n.values.size() > was.size()) return no("more values than it has fields");
            if (n.values.size() == 1 && was.size() > 1) {
                const std::string v = cut(n.file, n.values[0]);
                if (v == "0" || v == "NULL" || v == "{}") continue;
                if (!std::isdigit(static_cast<unsigned char>(v[0])) && v[0] != '"' && v[0] != '\'' && v[0] != '-' && !c) return no("one value in braces: a copy, or its first field's");
            }
            if (c) {
                for (size_t i = 0; i < n.values.size(); ++i) {
                    if (!was[i].second) return no("a value for a union with no name goes by its place");
                    edit(n.file, n.values[i].a, n.values[i].a, "." + was[i].second->name + " = ");
                }
                continue;
            }
            const auto given = [&](const auto& f) -> size_t {  // which value was its
                for (size_t i = 0; i < n.values.size(); ++i)
                    if (was[i] == f) return i;
                return n.values.size();
            };
            if (n.values.size() == was.size()) {
                for (size_t i = 0; i < now.size(); ++i)
                    if (const size_t v = given(now[i]); v != i) edit(n.file, n.values[i].a, n.values[i].b, cut(n.file, n.values[v]));
                continue;
            }
            size_t last = 0;
            for (size_t i = 0; i < now.size(); ++i)
                if (given(now[i]) < n.values.size()) last = i;
            std::string all;
            for (size_t i = 0; i <= last; ++i) {
                const size_t v = given(now[i]);
                if (v == n.values.size() && now[i].second && !now[i].second->value.empty()) return no("a field left out of these values has one of its own");
                all += (i ? ", " : "") + (v < n.values.size() ? cut(n.file, n.values[v]) : std::string("{}"));
            }
            edit(n.file, n.values.front().a, n.values.back().b, std::move(all));
        }
    }

    // ---- Several arrays.

    struct Group {
        std::string name;             // the member that is its array
        std::string type;             // the struct of its elements ("": it is one plain field)
        std::vector<size_t> fields;
    };

    // How a field's type is written outside the struct.
    std::string type_of(size_t f) const {
        const LayoutDecl& d = text_.decls[f];
        std::string t;
        bool own = false;
        const CodeTokens k(d.type, sig_tokens(d.type, {0, d.type.size()}));
        const std::string body = files_[text_.file].text.substr(text_.body.a, text_.body.b - text_.body.a);
        const CodeTokens b(body, sig_tokens(body, {0, body.size()}));
        for (size_t i = 0; !k.w(i).empty(); ++i) {
            if (k.w(i) == "alignas" || k.w(i) == "__attribute__" || k.w(i) == "decltype") own = true;
            if (k.name(i) && !plain_word(k.w(i)))
                for (size_t j = 1; !b.w(j).empty(); ++j)
                    if (b.w(j) == k.w(i) && (b.w(j - 1) == "enum" || b.w(j - 1) == "struct" || b.w(j - 1) == "class" || b.w(j - 1) == "union" || b.w(j - 1) == "using" || (b.w(j + 1) == ";" && b.w(0) == "typedef"))) own = true;
        }
        if (own) return "decltype(" + text_.name + "::" + d.names[0].name + ")";
        t = d.type;
        if (t.starts_with("mutable ")) t = t.substr(8);
        return t;
    }
    // A field declared outside it, with `count` elements of it ("": one).
    std::string field_of(size_t f, const std::string& count) const {
        const LayoutDeclarator& n = text_.decls[f].names[0];
        const std::string t = type_of(f), many = count.empty() ? "" : "[" + count + "]";
        if (t.starts_with("decltype")) return t + " " + n.name + many + ";";
        return declaration(t, n, many, "");
    }

    bool array_field(size_t f) const { return text_.decls[f].names[0].after.starts_with("["); }

    bool make_groups() {
        for (const LayoutDecl& d : text_.decls) {
            const std::string name = d.names.empty() ? "" : d.names[0].name;
            if (d.nameless) return refuse("a union in it has no name"), false;
            if (d.bits) return refuse("it has bit fields"), false;
            if (d.names[0].after.find("][") != std::string::npos) return refuse(name + " has rows of arrays"), false;
            const CodeTokens k(d.type, sig_tokens(d.type, {0, d.type.size()}));
            for (size_t i = 0; !k.w(i).empty(); ++i)
                if (one_of(k.w(i), kUncopied) && d.names[0].before.empty()) return refuse(name + " can't be copied"), false;
            if (to_.kind == DataLayout::kArrays && one_of(name, kItsOwn)) return refuse("the arrays' type has a " + name + "() of its own"), false;
        }
        if (text_.derived) return refuse("it has a base, whose fields would stay behind"), false;
        if (text_.hidden) return refuse("some of its fields are private"), false;
        if (text_.locked) return refuse("some of its fields are const or references"), false;
        for (size_t g = 0; g < to_.groups.size(); ++g) {
            Group n;
            n.fields = to_.groups[g].fields;
            const std::string& first = text_.decls[n.fields[0]].names[0].name;
            if (to_.kind == DataLayout::kSplit) {
                n.name = g ? "rest" : "used", n.type = g ? "Rest" : "Used";
            } else {
                n.name = first;
                // (std::vector<bool> packs its bits, and an array can't be a vector's element.)
                const bool boolean = type_of(n.fields[0]) == "bool" && text_.decls[n.fields[0]].names[0].before.empty();
                if (boolean || array_field(n.fields[0])) {
                    n.type = first;
                    n.type[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(n.type[0])));
                    if (n.type == first) n.type += "Field";
                }
            }
            groups_.push_back(std::move(n));
        }
        return true;
    }
    // Where field f is, in arrays of the new kind: before the index, after it.
    std::pair<std::string, std::string> path_to(size_t f, bool fixed) const {
        const std::string& name = text_.decls[f].names[0].name;
        for (const Group& g : groups_)
            if (std::ranges::contains(g.fields, f)) return {"." + g.name, g.type.empty() || (fixed && to_.kind == DataLayout::kArrays) ? "" : "." + name};
        return {};
    }

    std::string new_type() const {
        const std::string s = text_.name, in = text_.indent + "    ";
        const auto fresh = [&](std::initializer_list<const char*> names) -> std::string {
            for (const char* n : names)
                if (std::ranges::none_of(groups_, [&](const Group& g) { return g.name == n; })) return n;
            return "value_";
        };
        const std::string i = fresh({"i", "at", "index"}), n = fresh({"n", "count", "how_many"}), p = fresh({"p", "one", "from"}), a = fresh({"k", "a", "each"});
        std::string out = "\n" + text_.indent + "// " + s + " in " + (to_.kind == DataLayout::kSplit ? "two arrays: the fields that loops use, and the rest.\n" : "arrays, one for each field.\n");
        out += text_.indent + "struct " + out_.type + " {\n";
        const auto each = [&](const auto& says) {
            std::string all;
            for (const Group& g : groups_) all += (all.empty() ? "" : " ") + says(g);
            return all;
        };
        const auto of = [&](const Group& g, const std::string& from) { return g.type.empty() ? from + "." + g.name : g.name + "_of(" + from + ")"; };
        for (const Group& g : groups_) {
            if (g.type.empty()) continue;
            out += in + "struct " + g.type + " {\n";
            for (const size_t f : g.fields) out += in + "    " + field_of(f, "") + "\n";
            out += in + "};\n";
        }
        for (const Group& g : groups_) {
            std::string t = g.type;
            if (t.empty()) t = type_of(g.fields[0]) + (type_of(g.fields[0]).starts_with("decltype") ? "" : text_.decls[g.fields[0]].names[0].before);
            if (t.ends_with('(')) t.pop_back();
            if (g.type.empty() && text_.decls[g.fields[0]].names[0].before.starts_with('(')) t = "decltype(" + s + "::" + g.name + ")";
            out += in + "std::vector<" + t + "> " + g.name + ";\n";
        }
        out += "\n" + in + out_.type + "() = default;\n";
        out += in + "explicit " + out_.type + "(std::size_t " + n + ") { resize(" + n + "); }\n";
        const std::string& one = groups_[0].name;
        out += in + "std::size_t size() const { return " + one + ".size(); }\n";
        out += in + "bool empty() const { return " + one + ".empty(); }\n";
        out += in + "void clear() { " + each([&](const Group& g) { return g.name + ".clear();"; }) + " }\n";
        out += in + "void reserve(std::size_t " + n + ") { " + each([&](const Group& g) { return g.name + ".reserve(" + n + ");"; }) + " }\n";
        out += in + "void resize(std::size_t " + n + ") {\n" + in + "    const " + s + " " + p + "{};\n" + in + "    " + each([&](const Group& g) { return g.name + ".resize(" + n + ", " + of(g, p) + ");"; }) + "\n" + in + "}\n";
        out += in + "void push_back(const " + s + "& " + p + ") { " + each([&](const Group& g) { return g.name + ".push_back(" + of(g, p) + ");"; }) + " }\n";
        out += in + "void pop_back() { " + each([&](const Group& g) { return g.name + ".pop_back();"; }) + " }\n";
        // One of them, put together and taken apart.
        const auto copy = [&](size_t f, const std::string& to, const std::string& from) {
            const std::string& x = text_.decls[f].names[0].name;
            if (array_field(f)) return "for (std::size_t " + a + " = 0; " + a + " < std::size(" + to + "." + x + "); ++" + a + ") " + to + "." + x + "[" + a + "] = " + from + "." + x + "[" + a + "];";
            return to + "." + x + " = " + from + "." + x + ";";
        };
        out += in + s + " get(std::size_t " + i + ") const {\n" + in + "    " + s + " " + p + "{};\n";
        for (const Group& g : groups_)
            for (const size_t f : g.fields) out += in + "    " + (g.type.empty() ? p + "." + g.name + " = " + g.name + "[" + i + "];" : copy(f, p, g.name + "[" + i + "]")) + "\n";
        out += in + "    return " + p + ";\n" + in + "}\n";
        out += in + "void set(std::size_t " + i + ", const " + s + "& " + p + ") { " + each([&](const Group& g) { return g.name + "[" + i + "] = " + of(g, p) + ";"; }) + " }\n";
        for (const Group& g : groups_) {
            if (g.type.empty()) continue;
            out += in + "static " + g.type + " " + g.name + "_of(const " + s + "& " + p + ") {\n" + in + "    " + g.type + " to{};\n";
            for (const size_t f : g.fields) out += in + "    " + copy(f, "to", p) + "\n";
            out += in + "    return to;\n" + in + "}\n";
        }
        return out + text_.indent + "};";
    }

    // Past the bracket that closes after an index (or at once: front()).
    u64 past_index(const LayoutUse& u) const {
        const std::string& t = files_[u.file].text;
        const u64 from = u.index.empty() ? u.of.b : u.index.b;
        const size_t at = t.find_first_of("])", from);
        return at == std::string::npos ? u.all.b : at + 1;
    }

    // Why a use of a C array can't be followed ("": it can).
    std::string held(const LayoutUse& u) const {
        switch (u.what) {
        case LayoutUse::kField: return {};
        case LayoutUse::kCall: return u.method == "size" ? "" : "its " + u.method + "() is used";
        case LayoutUse::kWhole: return u.method.empty() ? "it is used whole" : "it is given to " + u.method + "()";
        case LayoutUse::kElement:
        case LayoutUse::kAssigned: return "one of its elements is used whole";
        case LayoutUse::kOther: break;
        }
        return "a pointer to one of its elements, or a function of it, is used";
    }
    std::string taken_why(size_t t) const {
        const LayoutTaken& x = code_.taken[t];
        if (!x.why.empty()) return x.why;
        u64 last = x.header.b;
        for (const LayoutUse& u : code_.uses)
            if (u.taken == t) last = std::max(last, u.all.b);
        for (const LayoutUse& u : code_.uses) {
            // (An index that is itself looked up in an array taken apart.)
            if (u.file == x.file && x.index.a <= u.all.a && u.all.b <= x.index.b && !x.index.empty() && u.array != ~size_t{0} && converted(u.array)) return "its index is looked up in " + cut(u.file, u.of);
            if (x.copy && u.taken != t && u.file == x.file && x.header.b < u.all.a && u.all.a < last && (u.written || u.what == LayoutUse::kAssigned || u.what == LayoutUse::kOther || u.what == LayoutUse::kWhole))
                return x.name + " is a copy, and " + cut(u.file, u.of.a == u.of.b ? u.all : u.of) + " may change while it is in use";
            if (u.taken != t) continue;
            if (x.copy && (u.written || u.what == LayoutUse::kAssigned)) return x.name + " is a copy, and is changed";
            if (u.what == LayoutUse::kOther || (x.pointer && u.what != LayoutUse::kField)) return x.name + (x.pointer ? " is used as a pointer" : " is given on by reference, or a function of it is called");
        }
        return {};
    }
    bool converted(size_t a) const { return code_.arrays[a].kind == LayoutArray::kVector || fixed_.contains(a); }

    void taken_apart() {
        if (!make_groups()) return;
        // The C arrays every use of which can be followed.
        for (size_t a = 0; a < code_.arrays.size(); ++a) {
            const LayoutArray& x = code_.arrays[a];
            if (x.kind != LayoutArray::kFixed || x.parameter) continue;
            std::string why;
            const std::string value = cut(x.file, x.value);
            std::string bare;
            for (const char ch : value)
                if (!std::isspace(static_cast<unsigned char>(ch)) && ch != '=') bare += ch;
            const bool defaults = std::ranges::any_of(text_.decls, [](const LayoutDecl& d) { return !d.names[0].value.empty(); });
            if (!x.alone) why = "it is declared beside another";
            else if (!x.plain) why = "it has rows";
            else if (x.count.empty()) why = "its size is not written there";
            else if (!bare.empty() && bare != "{}" && bare != "{0}") why = "it begins with values";
            else if (defaults || (text_.constructed && !text_.c)) why = "its elements begin with values of their own";
            else if (!x.local && x.holder.empty() && std::ranges::count_if(code_.arrays, [&](const LayoutArray& o) { return o.name == x.name && o.kind == LayoutArray::kFixed && !o.local && o.holder.empty(); }) > 1) why = "it is declared in several places";
            fixed_.insert(a);
            if (why.empty())
                for (const LayoutUse& u : code_.uses)
                    if (u.array == a && u.taken == ~size_t{0})
                        if (why = held(u); !why.empty()) break;
            if (why.empty())
                for (size_t t = 0; t < code_.taken.size(); ++t) {
                    if (code_.taken[t].array != a) continue;
                    why = taken_why(t);
                    for (const LayoutUse& u : code_.uses)
                        if (why.empty() && u.taken == t) why = held(u);
                    if (!why.empty()) break;
                }
            if (why.empty()) continue;
            fixed_.erase(a);
            out_.stay.push_back({x.file, x.type.a, x.name + " stays an array of " + text_.name + ": " + why});
        }
        if (fixed_.empty() && code_.vectors.empty()) {
            if (out_.stay.empty()) return refuse("the project has no std::vector or C array of it to take apart");
            return refuse(out_.stay[0]);
        }

        if (!code_.vectors.empty()) {
            out_.type = text_.name + "Arrays";
            while (std::ranges::any_of(files_, [&](const LayoutSource& f) { return f.text.find(out_.type) != std::string::npos; })) out_.type += "2";
            edit(text_.file, text_.end, text_.end, "\n" + new_type());
            includes();
        }
        for (const LayoutVector& v : code_.vectors) {
            edit(v.file, v.at.a, v.at.b, out_.type);
            if (!v.why.empty()) left(v.file, v.at.a, v.why);
        }
        for (const LayoutArray& a : code_.arrays) {
            if (a.kind != LayoutArray::kVector || a.value.empty()) continue;
            const std::string v = cut(a.file, a.value);
            const CodeTokens k(v, sig_tokens(v, {0, v.size()}));
            const size_t at = k.w(0) == "=" ? 1 : 0;
            bool several = false;
            for (size_t i = at + 1; !k.w(i).empty(); ++i) {
                if (k.w(i) == "(" || k.w(i) == "[" || k.w(i) == "{") i = k.closed(i, v.size()) - 1;
                else several = several || k.w(i) == ",";
            }
            if ((k.w(at) == "{" && k.w(at + 1) != "}") || (!at && several)) left(a.file, a.value.a, a.name + " begins with values");
        }
        for (const size_t a : fixed_) fixed(code_.arrays[a]);

        std::vector<std::string> taken(code_.taken.size());
        for (size_t t = 0; t < code_.taken.size(); ++t) {
            const LayoutTaken& x = code_.taken[t];
            if (x.array == ~size_t{0} || !converted(x.array)) continue;
            if (taken[t] = taken_why(t); !taken[t].empty()) {
                left(x.file, x.header.a, x.name + ": " + taken[t]);
                continue;
            }
            const std::string of = cut(x.file, x.of);
            if (x.loop) {
                const std::string end = fixed_.contains(x.array) ? cut(code_.arrays[x.array].file, code_.arrays[x.array].count) : of + ".size()";
                edit(x.file, x.header.a, x.header.b, "std::size_t " + x.free_index + " = 0; " + x.free_index + " < " + end + "; ++" + x.free_index);
            } else {
                const std::string& t2 = files_[x.file].text;
                const size_t nl = x.header.a ? t2.rfind('\n', x.header.a - 1) : std::string::npos;
                u64 a = nl == std::string::npos ? 0 : nl + 1, b = x.header.b;
                while (b < t2.size() && (t2[b] == ' ' || t2[b] == '\t')) ++b;
                const bool lone = t2.find_first_not_of(" \t", a) == x.header.a && b < t2.size() && t2[b] == '\n';
                edit(x.file, lone ? a : x.header.a, lone ? b + 1 : x.header.b, "");
            }
        }
        for (const LayoutUse& u : code_.uses) use(u, taken);
    }

    void use(const LayoutUse& u, const std::vector<std::string>& taken) {
        const size_t none = ~size_t{0};
        if (u.taken != none) {
            const LayoutTaken& t = code_.taken[u.taken];
            if (t.array == none || !converted(t.array) || !taken[u.taken].empty()) return;
            const std::string of = cut(t.file, t.of), at = t.loop ? t.free_index : cut(t.file, t.index);
            if (u.what == LayoutUse::kField) {
                const auto [before, after] = path_to(u.field, fixed_.contains(t.array));
                edit(u.file, u.all.a, u.all.b, of + before + "[" + at + "]" + after);
            } else if (u.what == LayoutUse::kAssigned) {
                edit(u.file, u.all.a, u.value.a, of + ".set(" + at + ", ");
                edit(u.file, u.value.b, u.value.b, ")");
            } else {
                edit(u.file, u.all.a, u.all.b, of + ".get(" + at + ")");
            }
            return;
        }
        if (u.array == none || !converted(u.array)) return;
        const std::string of = cut(u.file, u.of);
        const u64 past = u.array == none ? 0 : past_index(u);
        const LayoutArray& a = code_.arrays[u.array];
        if (!a.plain && a.kind == LayoutArray::kVector) return;  // (its type is in `left`)
        switch (u.what) {
        case LayoutUse::kField: {
            const auto [before, after] = path_to(u.field, fixed_.contains(u.array));
            edit(u.file, u.of.b, u.of.b, before);
            edit(u.file, past, u.all.b, after);
            return;
        }
        case LayoutUse::kElement:
        case LayoutUse::kAssigned: {
            const bool sets = u.what == LayoutUse::kAssigned;
            if (u.index.empty()) return edit(u.file, u.of.b, past, ".get(" + (u.method == "back" ? of + ".size() - 1" : std::string("0")) + ")");
            edit(u.file, u.of.b, u.index.a, sets ? ".set(" : ".get(");
            if (sets) edit(u.file, u.index.b, u.value.a, ", "), edit(u.file, u.value.b, u.value.b, ")");
            else edit(u.file, u.index.b, past, ")");
            return;
        }
        case LayoutUse::kCall:
            if (fixed_.contains(u.array)) return;
            if (!one_of(u.method, kSame)) left(u.file, u.all.a, of + "." + u.method + "() is not in " + out_.type);
            return;
        case LayoutUse::kWhole:
            if (!u.method.empty()) left(u.file, u.all.a, of + " is given to " + u.method + "()");
            return;
        case LayoutUse::kOther:
            left(u.file, u.all.a, u.index.empty() && u.method.empty() ? of + " is used by its address" : u.index.empty() ? of + "." + u.method + "() is not in " + out_.type : "an element of " + of + (u.method.empty() || u.method == "at" ? " is used by reference" : " is asked for " + u.method + "()"));
            return;
        }
    }

    // `static struct S ps[N];` to `static struct { float x[N]; ... } ps;`.
    void fixed(const LayoutArray& a) {
        const std::string count = cut(a.file, a.count), &t = files_[a.file].text;
        std::string indent;
        for (size_t at = a.type.a ? t.rfind('\n', a.type.a - 1) + 1 : 0; at < t.size() && (t[at] == ' ' || t[at] == '\t'); ++at) indent += t[at];
        std::string out = "struct {\n";
        for (const Group& g : groups_) {
            if (to_.kind == DataLayout::kArrays) {
                out += indent + "    " + field_of(g.fields[0], count) + "\n";
                continue;
            }
            out += indent + "    struct {\n";
            for (const size_t f : g.fields) out += indent + "        " + field_of(f, "") + "\n";
            out += indent + "    } " + g.name + "[" + count + "];\n";
        }
        edit(a.file, a.type.a, a.type.b, out + indent + "} " + a.name);
    }

    void includes() {
        const std::string& t = files_[text_.file].text;
        const bool copies = std::ranges::any_of(text_.decls, [](const LayoutDecl& d) { return d.names[0].after.starts_with("["); });
        std::string add;
        for (const char* h : {"cstddef", "iterator", "vector"})
            if ((copies || h[0] != 'i') && t.find("#include <" + std::string(h) + ">") == std::string::npos) add += "#include <" + std::string(h) + ">\n";
        if (add.empty()) return;
        // After the last #include before the struct, else after #pragma once or the guard, else first.
        u64 at = 0;
        bool found = false;
        for (size_t line = 0; line < text_.body.a;) {
            const size_t nl = std::min(t.find('\n', line), t.size() - 1);
            const std::string_view l = std::string_view(t).substr(line, nl - line);
            if (l.starts_with("#include")) at = nl + 1, found = true;
            else if (!found && (l.starts_with("#pragma once") || l.starts_with("#define"))) at = nl + 1;
            line = nl + 1;
        }
        edit(text_.file, at, at, add);
    }

    const std::vector<LayoutSource>& files_;
    const LayoutText& text_;
    const LayoutCode& code_;
    const DataLayout& to_;
    LayoutChange& out_;
    std::vector<Group> groups_;
    std::set<size_t> fixed_;
};

}  // namespace

LayoutChange layout_change(const std::vector<LayoutSource>& files, const LayoutText& text, const LayoutCode& code, const DataLayout& to) {
    LayoutChange out;
    Changer(files, text, code, to, &out).run();
    return out;
}

u64 layout_moved(const std::vector<PlanEdit>& edits, u64 at) {
    u64 out = at;
    for (const PlanEdit& e : edits)
        if (e.start <= at) out = out + e.text.size() - (std::min(e.end, at) - e.start);
    return out;
}

}  // namespace blit
