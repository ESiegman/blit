#include "srcgraph.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <set>

#include "flowpage.hpp"
#include "hdlindex.hpp"
#include "hdltokens.hpp"
#include "mdtext.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 40;            // includes in includes
constexpr size_t kMostRead = 200'000;   // files read, a header read again counted again

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

std::string under(const std::string& path, const std::string& root) { return !root.empty() && path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; }

std::string trimmed(std::string_view s) {  // (and each run of blanks one)
    std::string out;
    for (const char c : s) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!out.empty() && out.back() != ' ') out += ' ';
        } else {
            out += c;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Directives that are the language's own, not macros.
bool directive(std::string_view w) {
    static const std::set<std::string_view> k = {
        "define", "undef", "undefineall", "include", "ifdef", "ifndef", "elsif", "else", "endif", "timescale", "default_nettype", "resetall", "celldefine", "endcelldefine", "line",
        "pragma", "unconnected_drive", "nounconnected_drive", "begin_keywords", "end_keywords", "__FILE__", "__LINE__", "default_decay_time", "default_trireg_strength",
        "delay_mode_distributed", "delay_mode_path", "delay_mode_unit", "delay_mode_zero", "protect", "endprotect", "protected", "endprotected", "accelerate", "noaccelerate",
        "expand_vectornets", "noexpand_vectornets", "autoexpand_vectornets", "remove_gatenames", "noremove_gatenames", "remove_netnames", "noremove_netnames", "uselib",
        "suppress_faults", "nosuppress_faults", "enable_portfaults", "disable_portfaults"};
    return k.contains(w);
}

// The macros' names in a macro's own value.
std::vector<std::string> named_in(std::string_view value) {
    std::vector<std::string> out;
    for (size_t i = 0; i + 1 < value.size(); ++i) {
        if (value[i] != '`') continue;
        if (!word_char(value[i + 1])) {  // (``, `" and `\`")
            ++i;
            continue;
        }
        size_t e = i + 1;
        while (e < value.size() && word_char(value[e])) ++e;
        if (const std::string_view w = value.substr(i + 1, e - i - 1); !directive(w)) out.emplace_back(w);
        i = e - 1;
    }
    return out;
}

struct Reader {
    const SrcPlan& plan;
    const SrcIo& io;
    std::stop_token stop;
    const bool ordered = !plan.name.empty();  // (the files blit finds are in no order: nothing is said to come too late)
    SrcGraph g{};
    std::map<std::string, int> at{};  // by path
    std::map<std::string, std::optional<std::string>> texts{};

    struct Macro {
        int file = -1;
        u32 line = 0;
        std::string value;
        u32 source = 0;  // the source it was defined in the reading of (0: the list's)
        bool set = true;  // (false: `undef took it)
    };
    std::map<std::string, Macro, std::less<>> macros{};
    std::map<std::string, SrcMacro> said{};
    std::map<std::tuple<int, int, int>, size_t> edge_at{};
    // The source being read: its number, the files read in it.
    u32 source = 0;
    int source_file = -1;
    std::set<int> in_source{};
    std::map<int, u32> last_read{};    // a file whose contents were read: in which source
    std::map<int, u32> met_twice{};
    bool unsure = false;  // an include is not there: a macro may be from it
    size_t reads = 0;
    std::set<std::pair<int, std::string>> undefined_said{};
    struct Pending {
        int file = 0;
        u32 line = 0, col = 0;
        std::string name;
    };
    std::vector<Pending> undefined{};
    // The units (modules, packages, entities) in the order read, and what is asked of them.
    struct Unit {
        std::string kind, name;
        int file = 0;
        u32 line = 0;
        size_t seq = 0;
        u32 source = 0;
    };
    std::vector<Unit> units{};
    std::vector<Unit> asked{};
    size_t seq = 0;

    int file(const std::string& path, SrcFile::Kind kind) {
        const auto [it, fresh] = at.try_emplace(path, static_cast<int>(g.files.size()));
        if (fresh) {
            SrcFile f;
            f.path = path, f.kind = kind;
            g.files.push_back(std::move(f));
        }
        return it->second;
    }
    SrcFile& f(int i) { return g.files[static_cast<size_t>(i)]; }

    SrcEdge& edge(SrcEdge::Kind kind, int from, int to, u32 line) {
        const auto [it, fresh] = edge_at.try_emplace(std::tuple(static_cast<int>(kind), from, to), g.edges.size());
        if (fresh) g.edges.push_back({kind, from, to, line, {}, false});
        return g.edges[it->second];
    }
    static void name(SrcEdge* e, const std::string& n) {
        if (std::ranges::find(e->names, n) == e->names.end()) e->names.push_back(n);
    }

    void problem(int in, u32 line, u32 col, bool warning, std::string message) { g.problems.push_back({f(in).path, line, col, warning, std::move(message)}); }
    std::string place(int in, u32 line) const { return leaf(g.files[static_cast<size_t>(in)].path) + ":" + std::to_string(line); }

    const std::string* text(const std::string& path) {
        const auto [it, fresh] = texts.try_emplace(path);
        std::string t;
        if (fresh && io.read && io.read(path, &t)) it->second = std::move(t);
        return it->second ? &*it->second : nullptr;
    }

    // ------------------------------------------------------ includes

    std::string find_include(const std::string& name, const std::string& from) {
        auto is = [&](const std::string& p) { return text(p) != nullptr; };
        if (name.starts_with('/')) return is(name) ? name : std::string();
        const size_t slash = from.rfind('/');
        std::vector<std::string> dirs = {from.substr(0, slash == std::string::npos ? 0 : slash)};
        dirs.insert(dirs.end(), plan.incdirs.begin(), plan.incdirs.end());
        dirs.push_back(plan.run_dir);
        for (const std::string& d : dirs)
            if (const std::string p = joined(d, name); is(p)) return p;
        if (plan.by_name)
            for (const SrcRead& r : plan.reads)
                if (r.kind == SrcRead::kSource && r.there && leaf(r.path) == leaf(name) && is(r.path)) return r.path;
        return {};
    }
    static std::string joined(std::string dir, std::string_view name) {
        for (;;) {
            if (name.starts_with("./")) name.remove_prefix(2);
            else if (name.starts_with("../") && dir.find('/') != std::string::npos && !dir.ends_with("..")) name.remove_prefix(3), dir.erase(dir.rfind('/'));
            else return dir + "/" + std::string(name);
        }
    }

    // -------------------------------------------------------- macros

    void define(const std::string& name, std::string value, int in, u32 line, u32 col, const std::string& from = {}) {
        SrcMacro& m = said[name];
        const bool again = std::ranges::any_of(m.defined, [&](const SrcMacro::At& a) { return a.file == in && a.line == line && a.from == from; });
        if (!again) m.defined.push_back({in, from, line, value});
        const auto was = macros.find(name);
        if (in >= 0 && was != macros.end() && was->second.set && was->second.value != value && !(was->second.file == in && was->second.line == line)) {
            const Macro& w = was->second;
            auto shown = [](const std::string& v) { return v.empty() ? std::string("empty") : flow_cut(v, 40); };
            if (!again && ordered)
                problem(in, line, col, true, "`" + name + " is " + shown(value) + " from here on, and was " + shown(w.value) + (w.file >= 0 ? " from " + place(w.file, w.line) : std::string(" by the file list's define")) + ": which one a file gets depends on the order");
        }
        macros.insert_or_assign(name, Macro{in, line, std::move(value), source, true});
    }

    void use(std::string_view name, int in, u32 line, u32 col, int depth = 0) {
        const auto it = macros.find(name);
        if (it == macros.end() || !it->second.set) {
            if (!unsure && undefined_said.insert({in, std::string(name)}).second) undefined.push_back({in, line, col, std::string(name)});
            return;
        }
        const Macro& m = it->second;
        SrcMacro& s = said[std::string(name)];
        if (std::ranges::find(s.used, in, &std::pair<int, u32>::first) == s.used.end()) s.used.push_back({in, line});
        if (m.file >= 0 && m.file != in) {
            const bool includes = std::ranges::any_of(f(in).includes, [&](const SrcInclude& i) { return i.to == m.file; });
            if (includes) Reader::name(&edge(SrcEdge::kIncludes, in, m.file, line), std::string(name));
            else if (!in_source.contains(m.file)) Reader::name(&edge(SrcEdge::kMacro, m.file, in, line), std::string(name));
        }
        if (depth < 8)
            for (const std::string& n : named_in(m.value))
                if (n != name) use(n, in, line, col, depth + 1);
    }

    // --------------------------------------------------------- files

    // A Verilog file as its preprocessor reads it: what is left of it, the
    // rest blank, is read for its units. Whether anything was left.
    bool verilog(int me, std::vector<int>* stack) {
        const std::string path = f(me).path;
        const std::string* const t = text(path);
        if (!t || stop.stop_requested() || ++reads > kMostRead) return false;
        stack->push_back(me);
        in_source.insert(me);
        const std::string_view s = *t;
        std::string left(s);
        struct Arm {
            bool on = true, taken = false, outer = true;
        };
        std::vector<Arm> arms;
        auto reading = [&] { return arms.empty() || (arms.back().on && arms.back().outer); };
        bool any = false;
        u32 line = 1;
        size_t line_at = 0;
        size_t i = 0;
        auto col = [&](size_t k) { return static_cast<u32>(k - line_at + 1); };
        auto to = [&](size_t end, bool blank) {  // on to `end`, its lines counted
            for (end = std::min(end, s.size()); i < end; ++i) {
                if (s[i] == '\n') ++line, line_at = i + 1;
                else if (blank) left[i] = ' ';
            }
        };
        std::string guard;       // `ifndef GUARD, the first thing in it: its `define is no content
        bool first = true;
        while (i < s.size()) {
            const char c = s[i];
            if (std::isspace(static_cast<unsigned char>(c))) {
                to(i + 1, false);
                continue;
            }
            if (c == '/' && i + 1 < s.size() && (s[i + 1] == '/' || s[i + 1] == '*')) {
                const size_t end = s[i + 1] == '/' ? s.find('\n', i) : s.find("*/", i + 2);
                to(end == std::string_view::npos ? s.size() : end + (s[i + 1] == '/' ? 0 : 2), true);
                continue;
            }
            if (c == '"') {
                size_t e = i + 1;
                while (e < s.size() && s[e] != '"' && s[e] != '\n') e += s[e] == '\\' ? 2 : 1;
                any |= reading();
                first = false;
                to(e + 1, !reading());
                continue;
            }
            if (c != '`') {
                size_t e = i + 1;
                if (c == '\\') while (e < s.size() && !std::isspace(static_cast<unsigned char>(s[e]))) ++e;
                else if (word_char(c)) while (e < s.size() && word_char(s[e])) ++e;
                any |= reading();
                first = false;
                to(e, !reading());
                continue;
            }
            const size_t start = i;
            const u32 at_col = col(i);
            size_t e = i + 1;
            while (e < s.size() && word_char(s[e])) ++e;
            const std::string_view word = s.substr(i + 1, e - i - 1);
            // (The name after it.)
            size_t n0 = e;
            while (n0 < s.size() && (s[n0] == ' ' || s[n0] == '\t')) ++n0;
            size_t n1 = n0;
            while (n1 < s.size() && word_char(s[n1])) ++n1;
            const std::string_view next = s.substr(n0, n1 - n0);
            const bool on = reading();
            if (word == "ifdef" || word == "ifndef") {
                const auto m = macros.find(next);
                const bool known = m != macros.end() && m->second.set;
                const bool take = !next.empty() && known == (word == "ifdef");
                if (first && word == "ifndef") guard = std::string(next);
                arms.push_back({take, take, on});
                to(n1, true);
            } else if (word == "elsif" && !arms.empty()) {
                const auto m = macros.find(next);
                Arm& a = arms.back();
                a.on = !a.taken && m != macros.end() && m->second.set;
                a.taken |= a.on;
                to(n1, true);
            } else if (word == "else" && !arms.empty()) {
                arms.back().on = !arms.back().taken;
                arms.back().taken = true;
                to(e, true);
            } else if (word == "endif") {
                if (!arms.empty()) arms.pop_back();
                to(e, true);
            } else if (word == "define") {
                size_t end = n1;
                while (end < s.size() && s[end] != '\n') {
                    if (s[end] == '\\' && end + 1 < s.size() && (s[end + 1] == '\n' || s[end + 1] == '\r')) {
                        end = s.find('\n', end);
                        if (end == std::string_view::npos) end = s.size() - 1;
                        ++end;
                        continue;
                    }
                    if (s[end] == '/' && end + 1 < s.size() && s[end + 1] == '/') break;
                    ++end;
                }
                if (on && !next.empty()) {
                    std::string_view value = s.substr(n1, end - n1);
                    if (value.starts_with('(')) {  // (its parameters)
                        const size_t close = value.find(')');
                        value = close == std::string_view::npos ? std::string_view() : value.substr(close + 1);
                    }
                    std::string v;
                    for (const char x : value) v += x == '\\' ? ' ' : x;
                    define(std::string(next), trimmed(v), me, line, at_col);
                    any |= next != guard;
                }
                to(end, true);
            } else if (word == "undef" || word == "undefineall") {
                if (on)
                    for (auto& [n, m] : macros)
                        if (word == "undefineall" || n == next) m.set = false;
                to(word == "undef" ? n1 : e, true);
            } else if (word == "include") {
                size_t end = s.find('\n', n0);
                if (end == std::string_view::npos) end = s.size();
                std::string_view what = s.substr(n0, end - n0);
                std::string named(what);
                if (on && what.starts_with('`')) {  // (`include `HEADER)
                    size_t m1 = 1;
                    while (m1 < what.size() && word_char(what[m1])) ++m1;
                    const std::string_view m = what.substr(1, m1 - 1);
                    use(m, me, line, at_col);
                    const auto v = macros.find(m);
                    named = v != macros.end() ? v->second.value : std::string();
                    end = n0 + m1;
                    if (named.empty()) unsure = true;
                } else if (what.starts_with('"') || what.starts_with('<')) {
                    if (const size_t close = what.find(what[0] == '"' ? '"' : '>', 1); close != std::string_view::npos) end = n0 + close + 1;
                }
                const u32 inc_line = line;
                to(end, true);
                if (on && named.size() > 1 && (named[0] == '"' || named[0] == '<')) {
                    if (const size_t close = named.find(named[0] == '"' ? '"' : '>', 1); close != std::string::npos) {
                        any = true;
                        include(me, named.substr(1, close - 1), inc_line, static_cast<u32>(n0 - start) + at_col, stack);
                    }
                }
            } else if (word == "protected") {  // (encrypted: nothing in it is words)
                const size_t end = s.find("`endprotected", i);
                any |= on;
                to(end == std::string_view::npos ? s.size() : end, true);
            } else if (directive(word) || word.empty()) {
                if (word == "timescale" || word == "default_nettype" || word == "line" || word == "pragma" || word == "uselib" || word == "begin_keywords") e = std::min(s.find('\n', e), s.size());
                to(word.empty() ? i + 1 : e, true);
            } else {
                if (on) use(word, me, line, at_col), any = true;
                to(e, !on);
            }
            first = false;
        }
        if (any) units_of(me, left);
        stack->pop_back();
        return any;
    }

    void include(int me, const std::string& name, u32 line, u32 col, std::vector<int>* stack) {
        const std::string found = find_include(name, f(me).path);
        auto& mine = f(me).includes;
        auto have = std::ranges::find_if(mine, [&](const SrcInclude& i) { return i.line == line && i.name == name; });
        const bool fresh = have == mine.end();
        if (found.empty()) {
            unsure = true;
            if (!fresh) return;
            mine.push_back({name, line, col, -1});
            const int gone = file(name, SrcFile::kHeader);
            f(gone).there = false;
            f(me).includes.back().to = gone;
            edge(SrcEdge::kIncludes, me, gone, line);
            problem(me, line, col, false, "\"" + name + "\" is not there: not beside this file, nor in " + (plan.incdirs.empty() ? std::string("an include folder (there are none)") : plan.incdirs.size() == 1 ? std::string("the include folder") : "the " + std::to_string(plan.incdirs.size()) + " include folders"));
            return;
        }
        const int it = file(found, SrcFile::kHeader);
        if (fresh) f(me).includes.push_back({name, line, col, it}), edge(SrcEdge::kIncludes, me, it, line);
        if (std::ranges::count(*stack, it) > 1 || stack->size() > static_cast<size_t>(kDeepest)) {
            if (undefined_said.insert({it, "\n"}).second) problem(me, line, col, false, name + " includes itself, and nothing stops it: it wants an `ifndef around it");
            return;
        }
        const size_t units_were = units.size();
        const bool any = vhdl_source_name(found) ? false : verilog(it, stack);
        if (any) again(it, me, line, col, units.size() > units_were);
    }

    // A file's contents read, by an include (from `by`, at a line) or as a source: whether they were before.
    void again(int it, int by, u32 line, u32 col, bool declares) {
        const auto was = last_read.find(it);
        if (was != last_read.end()) {
            const bool same_source = was->second == source;
            const bool listed = f(it).order > 0;
            if (same_source || declares || (listed && !f(it).declares.empty())) {
                f(it).twice = true;
                if ((declares || !f(it).declares.empty()) && met_twice.emplace(it, line).second) {
                    const std::string what = f(it).declares.empty() ? std::string("what is in it") : f(it).declares[0];
                    problem(by, line, col, true, leaf(f(it).path) + " is read twice, so " + what + " is declared twice: " + (listed ? "the build reads it as a source too" : "it wants an `ifndef around it"));
                }
            }
        }
        last_read[it] = source;
    }

    // -------------------------------------------------------- units

    void declare(int me, std::string kind, std::string name, u32 line) {
        const std::string shown = kind + " " + name;
        if (std::ranges::find(f(me).declares, shown) == f(me).declares.end()) f(me).declares.push_back(shown);
        units.push_back({std::move(kind), std::move(name), me, line, seq++, source});
    }

    void units_of(int me, const std::string& left) {
        const std::vector<HdlTok> t = verilog_tokens(left);
        for (size_t k = 0; k + 1 < t.size(); ++k) {
            const std::string& w = t[k].text;
            if (w == "module" || w == "macromodule" || w == "interface" || w == "program" || w == "package") {
                size_t n = k + 1;
                if (t[n].text == "automatic" || t[n].text == "static") ++n;
                const bool after = k > 0 && (t[k - 1].text == "virtual" || t[k - 1].text == "extern" || t[k - 1].text == "(" || t[k - 1].text == ",");
                if (!after && n < t.size() && t[n].ident && !verilog_keyword(t[n].text)) declare(me, w == "macromodule" ? "module" : w, t[n].text, t[k].line);
            } else if (t[k].ident && k + 2 < t.size() && t[k + 1].text == ":" && t[k + 2].text == ":" && t[k + 1].end == t[k + 2].off) {
                asked.push_back({"package", w, me, t[k].line, seq++, source});
            }
        }
    }

    void vhdl(int me) {
        const std::string* const t = text(f(me).path);
        if (!t) return;
        const std::vector<HdlTok> k = vhdl_tokens(*t);
        auto word = [&](size_t i) -> const std::string& {
            static const std::string kNone;
            return i < k.size() ? k[i].low : kNone;
        };
        auto ask = [&](const char* kind, const std::string& name, u32 line) { asked.push_back({kind, name, me, line, seq++, source}); };
        for (size_t i = 0; i < k.size(); ++i) {
            const std::string& w = k[i].low;
            const bool starts = i == 0 || word(i - 1) == ";";
            if (w == "entity" && word(i + 2) == "is" && starts) declare(me, "entity", word(i + 1), k[i].line);
            else if (w == "package" && word(i + 1) == "body" && starts) ask("package", word(i + 2), k[i].line);
            else if (w == "package" && word(i + 2) == "is" && starts) declare(me, "package", word(i + 1), k[i].line);
            else if (w == "context" && word(i + 2) == "is" && starts) declare(me, "context", word(i + 1), k[i].line);
            else if (w == "architecture" && word(i + 2) == "of" && starts) ask("entity", word(i + 3), k[i].line);
            else if (w == "use" && word(i + 2) == "." && word(i + 1) != "entity") ask("package", word(i + 3), k[i].line);
            else if (w == "context" && word(i + 2) == ".") ask("context", word(i + 3), k[i].line);
            else if (w == "entity" && word(i + 2) == ".") ask("entity", word(i + 3), k[i].line);
        }
    }

    void link_units() {
        std::map<std::pair<std::string, std::string>, const Unit*> first;
        for (const Unit& u : units) {
            const std::string space = u.kind == "package" || u.kind == "context" ? u.kind : "module";
            const auto [it, fresh] = first.try_emplace({space, u.name}, &u);
            if (!fresh && it->second->file != u.file && undefined_said.insert({u.file, "\n" + u.kind + " " + u.name}).second)
                problem(u.file, u.line, 1, true, u.kind + " " + u.name + " is declared in " + place(it->second->file, it->second->line) + " too");
        }
        std::set<std::tuple<int, std::string>> done;
        for (const Unit& a : asked) {
            const auto it = first.find({a.kind == "entity" ? "module" : a.kind, a.name});
            if (it == first.end() || it->second->file == a.file || !done.insert({a.file, a.kind + " " + a.name}).second) continue;
            const Unit& u = *it->second;
            const bool early = ordered && !plan.by_name && u.seq > a.seq && u.source != a.source;  // (Vivado puts its units in order itself)
            SrcEdge& e = edge(SrcEdge::kUnit, u.file, a.file, a.line);
            name(&e, a.kind + " " + a.name);
            e.wrong |= early;
            if (early)
                problem(a.file, a.line, 1, true, a.kind + " " + a.name + " is used here, and " + leaf(f(u.file).path) + " that declares it is read later (" + ordinal(f(u.file).order) + ", this one " + ordinal(f(a.file).order) + ")");
        }
    }
    static std::string ordinal(u32 n) { return n ? "number " + std::to_string(n) : std::string("as an include"); }

    void link_undefined() {
        for (const Pending& p : undefined) {
            const auto it = said.find(p.name);
            const SrcMacro::At* const later = it != said.end() && !it->second.defined.empty() ? &it->second.defined[0] : nullptr;
            if (!later) {
                problem(p.file, p.line, p.col, false, "`" + p.name + " is not defined by anything the build reads");
                continue;
            }
            if (later->file >= 0 && later->file != p.file) {
                SrcEdge& e = edge(SrcEdge::kMacro, later->file, p.file, p.line);
                name(&e, p.name);
                e.wrong = ordered;
            }
            if (!ordered) continue;
            problem(p.file, p.line, p.col, false, "`" + p.name + " is used here before " + (later->file >= 0 ? place(later->file, later->line) : std::string("the list")) + " defines it");
        }
    }

    void run() {
        for (const SrcDefine& d : plan.defines) define(d.name, d.value, -1, d.line, 0, d.from);
        u32 order = 0;
        std::map<int, SrcRead> listed;
        for (const SrcRead& r : plan.reads) {
            if (stop.stop_requested()) return;
            const SrcFile::Kind kind = r.kind == SrcRead::kList ? SrcFile::kList : r.kind == SrcRead::kConstraint ? SrcFile::kConstraint : SrcFile::kSource;
            const int me = file(r.path, kind);
            f(me).read.push_back(r);
            if (!r.from.empty()) {
                const int by = file(r.from, SrcFile::kList);
                if (by != me) edge(SrcEdge::kReads, by, me, r.line);
            }
            if (!r.there) {
                f(me).there = false;
                if (r.kind == SrcRead::kList && r.from.empty()) problem(me, 1, 1, false, leaf(r.path) + " is not there");
                else if (!r.maybe && !r.from.empty()) problem(at.at(r.from), r.line, r.col, false, leaf(r.path) + " is not there: " + under(r.path, plan.run_dir));
                continue;
            }
            if (r.kind == SrcRead::kList) continue;
            const auto [was, fresh] = listed.try_emplace(me, r);
            if (!fresh) {
                if (r.maybe || was->second.maybe || r.from.empty()) continue;
                f(me).twice = true;
                problem(at.at(r.from), r.line, r.col, true, leaf(r.path) + " is read twice: first at " + leaf(was->second.from) + ":" + std::to_string(was->second.line));
                continue;
            }
            if (r.kind == SrcRead::kConstraint) continue;
            f(me).kind = SrcFile::kSource;  // (one an earlier source included, too)
            f(me).order = ++order;
            source = order, source_file = me;
            in_source.clear();
            const size_t units_were = units.size();
            if (vhdl_source_name(r.path)) {
                vhdl(me);
            } else {
                std::vector<int> stack;
                if (verilog(me, &stack) && !r.from.empty()) again(me, at.at(r.from), r.line, r.col, units.size() > units_were);
                else if (!text(r.path)) f(me).there = false;
            }
        }
        link_units();
        link_undefined();
        for (auto& [n, m] : said) {
            m.name = n;
            if (!m.used.empty() || std::ranges::any_of(m.defined, [](const SrcMacro::At& a) { return !a.value.empty() || a.file < 0; })) g.macros.push_back(std::move(m));  // (else a guard)
        }
        std::ranges::stable_sort(g.problems, {}, &SrcProblem::warning);
    }
};

std::string some(const std::vector<std::string>& v, size_t most) {
    std::string s;
    for (size_t k = 0; k < v.size() && k < most; ++k) s += (k ? ", " : "") + v[k];
    return v.size() > most ? s + " and " + std::to_string(v.size() - most) + " more" : s;
}

}  // namespace

SrcGraph src_graph(const SrcPlan& plan, const SrcIo& io, std::stop_token stop) {
    Reader r{plan, io, std::move(stop)};
    r.run();
    return std::move(r.g);
}

DiagramPage src_graph_page(const SrcPlan& plan, const SrcGraph& g, const std::string& root, const std::string& chosen) {
    DiagramPage page;
    page.title = "Sources";
    size_t sources = 0, headers = 0, gone = 0, twice = 0, constraints = 0;
    for (const SrcFile& f : g.files) {
        sources += f.kind == SrcFile::kSource, headers += f.kind == SrcFile::kHeader && f.there, constraints += f.kind == SrcFile::kConstraint;
        gone += !f.there, twice += f.twice;
    }
    page.heading = plan.name.empty() ? "What the design is read from" : "What " + plan.name + " reads";
    const std::string about = flow_count(sources, "source", "sources") + (plan.name.empty() ? ", " : " in order, ") + flow_count(headers, "included file", "included files") + (constraints ? ", " + flow_count(constraints, "constraint file", "constraint files") : "") +
                              (gone ? ", " + std::to_string(gone) + " not there" : "") + (twice ? ", " + std::to_string(twice) + " read twice" : "");

    // What there is to look at, by file: said of its box.
    std::map<std::string, std::vector<const SrcProblem*>> wrong;
    for (const SrcProblem& p : g.problems) wrong[p.file].push_back(&p);
    std::vector<FlowBox> boxes;
    std::vector<size_t> joined(g.files.size());
    for (const SrcEdge& e : g.edges) ++joined[static_cast<size_t>(e.from)], ++joined[static_cast<size_t>(e.to)];
    int at = -1;
    for (const SrcFile& f : g.files) {
        FlowBox b;
        const std::string shown = under(f.path, root);
        const size_t slash = shown.rfind('/');
        b.name = (f.order && !plan.name.empty() ? std::to_string(f.order) + ". " : "") + leaf(shown);
        b.group = slash == std::string::npos ? std::string() : shown.substr(0, slash);
        b.look = f.kind == SrcFile::kList ? FlowBox::kRound : f.kind == SrcFile::kHeader ? FlowBox::kFile : FlowBox::kPlain;
        const auto w = wrong.find(f.path);
        b.mark = !f.there ? FlowBox::kBad : f.twice ? FlowBox::kWarn : w == wrong.end() ? FlowBox::kNone : std::ranges::all_of(w->second, &SrcProblem::warning) ? FlowBox::kWarn : FlowBox::kBad;
        b.what = !f.there ? "not there" : f.twice ? "read twice" : f.kind == SrcFile::kConstraint ? "constraints" : some(f.declares, 2);
        std::string& a = b.node.about;
        a = shown + (f.order && !plan.name.empty() ? ": read " + std::to_string(f.order) + " of " + std::to_string(sources) : "");
        if (w != wrong.end()) {
            a += " \xC2\xB7 " + w->second[0]->message + (w->second.size() > 1 ? " (and " + std::to_string(w->second.size() - 1) + " more)" : "");
        } else {
            if (!f.read.empty() && !f.read[0].from.empty()) a += " \xC2\xB7 " + leaf(f.read[0].from) + ":" + std::to_string(f.read[0].line);
            if (!f.declares.empty()) a += " \xC2\xB7 " + some(f.declares, 4);
        }
        // (One that is not there: to the line that names it.)
        b.node.file = f.path, b.node.line = 1;
        if (!f.there) {
            b.node.file.clear();
            if (!f.read.empty()) b.node.file = f.read[0].from, b.node.line = f.read[0].line;
            else
                for (const SrcEdge& e : g.edges)
                    if (&g.files[static_cast<size_t>(e.to)] == &f && b.node.file.empty()) b.node.file = g.files[static_cast<size_t>(e.from)].path, b.node.line = e.line;
        }
        if (f.path == chosen) at = static_cast<int>(boxes.size());
        boxes.push_back(std::move(b));
    }
    std::vector<FlowLine> lines;
    for (const SrcEdge& e : g.edges) {
        const SrcFile& to = g.files[static_cast<size_t>(e.to)];
        FlowLine l{static_cast<size_t>(e.from), static_cast<size_t>(e.to), some(e.names, 2), e.kind == SrcEdge::kMacro || e.kind == SrcEdge::kUnit, e.wrong || !to.there};
        if (e.names.size() > 2) l.label = e.names[0] + ", " + e.names[1] + " +" + std::to_string(e.names.size() - 2);
        lines.push_back(std::move(l));
    }
    if (boxes.empty()) page.diagrams.push_back({"", "", "Nothing is read.", {}});
    else flow_page(&page, "Files", boxes, lines, at, "files");
    page.diagrams[0].about = about + ". Solid: reads or includes. Dotted: uses its macro or package. Red: not there, or used before it is read" + (page.diagrams[0].about.empty() ? "" : ". " + page.diagrams[0].about);

    // The tables.
    std::string& md = page.details;
    md = "# " + page.heading + "\n\n" + about + ".\n\n";
    if (!g.problems.empty()) {
        md += "## To look at\n\n| Where | What |\n|---|---|\n";
        for (const SrcProblem& p : g.problems) md += "| " + flow_link(under(p.file, root), p.file, p.line) + " | " + md_escape(p.message) + " |\n";
        md += "\n";
    }
    if (!plan.not_told.empty()) {
        md += "## Lines blit could not work out\n\n| Line | Command |\n|---|---|\n";
        for (const auto& [line, text] : plan.not_told) md += "| " + flow_link(plan.name, plan.script, line) + " | " + md_escape(flow_cut(text, 100)) + " |\n";
        md += "\n";
    }
    auto included = [&](const SrcFile& f) {
        std::vector<std::string> v;
        for (const SrcInclude& i : f.includes)
            if (std::ranges::find(v, i.name) == v.end()) v.push_back(i.name);
        return some(v, 6);
    };
    md += std::string(plan.name.empty() ? "## Sources, in no order blit knows" : "## In the order read") + "\n\n| # | File | Read at | Includes | Declares |\n|---|---|---|---|---|\n";
    for (const SrcFile& f : g.files)
        if (f.order || (f.kind == SrcFile::kSource && !f.there)) {
            std::string by;
            for (const SrcRead& r : f.read)
                if (!r.from.empty()) by += (by.empty() ? "" : ", ") + leaf(r.from) + ":" + std::to_string(r.line) + (r.maybe ? " (perhaps)" : "");
            md += "| " + (f.order && !plan.name.empty() ? std::to_string(f.order) : std::string("-")) + " | " + (f.there ? flow_link(under(f.path, root), f.path, 0) : md_escape(under(f.path, root)) + " (not there)") + " | " + md_escape(by) + " | " + md_escape(included(f)) + " | " + md_escape(some(f.declares, 6)) + " |\n";
        }
    md += "\n";
    if (headers) {
        md += "## Included files\n\n| File | By | Includes |\n|---|---|---|\n";
        for (size_t i = 0; i < g.files.size(); ++i) {
            const SrcFile& f = g.files[i];
            if (f.kind != SrcFile::kHeader || !f.there) continue;
            std::vector<std::string> by;
            for (const SrcEdge& e : g.edges)
                if (e.kind == SrcEdge::kIncludes && static_cast<size_t>(e.to) == i) by.push_back(leaf(g.files[static_cast<size_t>(e.from)].path) + ":" + std::to_string(e.line));
            md += "| " + flow_link(under(f.path, root), f.path, 0) + " | " + md_escape(some(by, 6)) + " | " + md_escape(included(f)) + " |\n";
        }
        md += "\n";
    }
    if (!g.macros.empty()) {
        md += "## Macros\n\n| Macro | Defined | Value | Used in |\n|---|---|---|---|\n";
        for (const SrcMacro& m : g.macros) {
            std::vector<std::string> in;
            for (const auto& [f, line] : m.used) in.push_back(leaf(g.files[static_cast<size_t>(f)].path) + ":" + std::to_string(line));
            for (size_t k = 0; k < std::max<size_t>(1, m.defined.size()); ++k) {
                std::string where = "nowhere", value;
                if (k < m.defined.size()) {
                    const SrcMacro::At& a = m.defined[k];
                    const std::string file = a.file >= 0 ? g.files[static_cast<size_t>(a.file)].path : a.from;
                    where = file.empty() ? "the configuration" : flow_link(under(file, root), file, a.line);
                    value = a.value;
                }
                md += "| " + (k ? "" : md_escape(m.name)) + " | " + where + " | " + md_escape(flow_cut(value, 60)) + " | " + (k ? "" : md_escape(some(in, 6))) + " |\n";
            }
        }
        md += "\n";
    }
    if (constraints) {
        md += "## Constraint files\n\n";
        for (const SrcFile& f : g.files)
            if (f.kind == SrcFile::kConstraint) md += "- " + (f.there ? flow_link(under(f.path, root), f.path, 0) : md_escape(under(f.path, root)) + " (not there)") + "\n";
        md += "\n";
    }
    if (!plan.incdirs.empty() || !plan.libdirs.empty()) {
        md += "## Folders\n\n";
        for (const std::string& d : plan.incdirs) md += "- " + md_escape(under(d, root)) + ", looked in for includes\n";
        for (const std::string& d : plan.libdirs) md += "- " + md_escape(under(d, root)) + ", looked in for modules (its files are not on the graph)\n";
    }
    return page;
}

}  // namespace blit
