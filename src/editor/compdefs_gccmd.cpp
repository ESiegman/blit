// GCC's machine descriptions (.md in a GCC tree: gcc/config/riscv/riscv.md)
// as compdefs.hpp has them: their define_... forms read; the names a pattern
// gets for each value of its iterators ("add<mode>3" with GPR: addsi3,
// adddi3); the insn-*.cc files GCC's build makes of them, which say above
// each piece the line it is from; and what a pattern expands to, a copy for
// each value, as genemit and the others see it.
#include <algorithm>
#include <cctype>
#include <cstring>

#include "compdefs.hpp"
#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool symbol_char(char c) { return !std::isspace(static_cast<u8>(c)) && !std::strchr("()[]{}\";", c); }

// The places in a machine description's text, passed over as its own reader
// does (gcc/read-md.cc).
struct Cursor {
    std::string_view s;
    size_t i = 0;

    bool end() const { return i >= s.size(); }
    char ch() const { return i < s.size() ? s[i] : '\0'; }
    void space() {
        while (!end()) {
            if (std::isspace(static_cast<u8>(s[i]))) ++i;
            else if (s[i] == ';') i = std::min(s.find('\n', i), s.size());
            else if (s.substr(i, 2) == "/*") i = s.find("*/", i + 2) == std::string_view::npos ? s.size() : s.find("*/", i + 2) + 2;
            else break;
        }
    }
    // "...", without its quotes.
    std::string_view string() {
        const size_t from = ++i;
        while (!end() && s[i] != '"') i += s[i] == '\\' ? 2 : 1;
        i = std::min(i, s.size());
        const std::string_view out = s.substr(from, i - from);
        if (!end()) ++i;
        return out;
    }
    void braces() {
        int depth = 0;
        do {
            if (s[i] == '\\') ++i;
            else if (s[i] == '{') ++depth;
            else if (s[i] == '}') --depth;
            ++i;
        } while (depth > 0 && i < s.size());
        i = std::min(i, s.size());
    }
    std::string_view symbol() {
        const size_t from = i;
        while (!end() && symbol_char(s[i])) ++i;
        if (i == from && !end()) ++i;  // (a bracket that closes nothing)
        return s.substr(from, i - from);
    }
    // One expression, whatever it is: a list or a vector to its end.
    void expression() {
        space();
        int depth = 0;
        do {
            space();
            const char c = ch();
            if (end()) return;
            if (c == '(' || c == '[') ++depth, ++i;
            else if (c == ')' || c == ']') --depth, ++i;
            else if (c == '"') string();
            else if (c == '{') braces();
            else symbol();
        } while (depth > 0);
    }
};

// What a definition gives besides its name: the values of an iterator or an
// attribute, the constants of a list of them.
void values_of(Cursor c, CompilerDef* d, std::vector<CompilerDef>* parts) {
    auto part = [&](std::string_view name, size_t at) {
        CompilerDef p;
        p.kind = "constant";
        p.name = p.pattern = name;
        p.inside = d->name;
        p.part = true;
        p.start = p.name_at = at;
        p.end = at + name.size();
        parts->push_back(std::move(p));
    };
    if (d->kind == "define_subst_attr") {  // (NAME SUBST "without" "with")
        std::vector<std::string> v;
        for (c.space(); !c.end() && c.ch() == '"'; c.space()) v.emplace_back(c.string());
        if (v.size() == 3) d->bases.push_back(v[0]), d->values = {{"", v[1]}, {v[0], v[2]}};
        return;
    }
    const bool constants = d->kind == "define_constants" || d->kind == "define_c_enum" || d->kind == "define_enum";
    if (!constants && !d->kind.ends_with("_iterator") && d->kind != "define_mode_attr" && d->kind != "define_code_attr" && d->kind != "define_int_attr") return;
    c.space();
    if (c.ch() != '[') return;
    ++c.i;
    for (c.space(); !c.end() && c.ch() != ']'; c.space()) {
        const bool pair = c.ch() == '(';
        if (pair) ++c.i, c.space();
        const size_t at = c.i;
        const std::string_view key = c.ch() == '"' ? c.string() : c.symbol();
        std::string_view value;
        if (pair) {
            c.space();
            if (c.ch() == '"') value = c.string();
            else if (c.ch() != ')') value = c.symbol();
            while (c.space(), !c.end() && c.ch() != ')') c.expression();
            if (!c.end()) ++c.i;
        }
        if (constants) part(key, at);
        else d->values.emplace_back(key, value);
    }
}

void read_gccmd(DefFile* f) {
    Cursor c{f->text};
    for (c.space(); !c.end(); c.space()) {
        if (c.ch() != '(') {  // (nothing else belongs at the top; passed over)
            if (c.ch() == '"') c.string();
            else if (c.ch() == '{') c.braces();
            else c.symbol();
            continue;
        }
        const size_t start = c.i++;
        c.space();
        const std::string_view kind = symbol_char(c.ch()) ? c.symbol() : std::string_view();
        c.space();
        CompilerDef d;
        d.kind = kind;
        d.start = d.name_at = start;
        std::vector<CompilerDef> parts;
        if (kind == "include") {
            if (c.ch() == '"') f->includes.emplace_back(c.string());
        } else if (kind.starts_with("define_") && kind != "define_bypass") {
            if (c.ch() == '"' || (symbol_char(c.ch()) && !std::isdigit(static_cast<u8>(c.ch())))) {
                d.name_at = c.ch() == '"' ? c.i + 1 : c.i;
                d.name = c.ch() == '"' ? c.string() : c.symbol();
                d.pattern = d.name;
            }
            values_of(c, &d, &parts);
        }
        while (c.space(), !c.end() && c.ch() != ')') c.expression();
        if (!c.end()) ++c.i;
        d.end = c.i;
        if (!kind.starts_with("define_")) continue;
        // (Units and the like are named several in one string.)
        if ((kind == "define_cpu_unit" || kind == "define_query_cpu_unit" || kind == "define_automaton") && d.name.find(',') != std::string::npos) {
            size_t at = d.name_at;
            for (const std::string_view n : str_split(d.name, ',')) {
                CompilerDef one = d;
                const std::string_view t = str_trim(n);
                one.name = one.pattern = t;
                one.name_at = at + (n.find(t) == std::string_view::npos ? 0 : n.find(t));
                at += n.size() + 1;
                if (!t.empty()) f->defs.push_back(std::move(one));
            }
        } else {
            f->defs.push_back(std::move(d));
        }
        for (CompilerDef& p : parts) f->defs.push_back(std::move(p));
    }
}

// ---------------------------------------------------------------- iterators

using Values = std::vector<std::pair<std::string, std::string>>;  // an iterator, and the value it has

struct Iterators {
    const DefIndex& x;

    const CompilerDef* named(std::string_view name, std::string_view kind) const {
        const auto it = x.by_name.find(name);
        if (it == x.by_name.end()) return nullptr;
        for (const DefIndex::Ref r : it->second)
            if (x.at(r).kind.ends_with(kind) && !x.at(r).part) return &x.at(r);
        return nullptr;
    }
    // An iterator's values; one that is another iterator stands for its.
    std::vector<std::string> values(const CompilerDef& it, int depth = 0) const {
        std::vector<std::string> out;
        for (const auto& [v, condition] : it.values) {
            const CompilerDef* inner = depth < 4 ? named(v, "_iterator") : nullptr;
            if (!inner) out.push_back(v);
            else for (std::string& s : values(*inner, depth + 1)) out.push_back(std::move(s));
        }
        return out;
    }
    // What <attr> is for a value: false, it has none.
    bool attribute(std::string_view attr, std::string_view iterator_kind, const std::string& value, std::string* out) const {
        if (iterator_kind == "define_mode_iterator" && (attr == "mode" || attr == "MODE")) return *out = attr == "mode" ? str_lower(value) : value, true;
        if (iterator_kind == "define_code_iterator" && (attr == "code" || attr == "CODE")) {
            *out = value;
            if (attr == "CODE") std::ranges::transform(*out, out->begin(), [](char c) { return static_cast<char>(std::toupper(static_cast<u8>(c))); });
            return true;
        }
        const std::string kind = std::string(iterator_kind.substr(0, iterator_kind.rfind('_'))) + "_attr";
        const CompilerDef* a = named(attr, kind);
        if (!a) return false;
        for (const auto& [k, v] : a->values)
            if (k == value) return *out = v, true;
        return false;
    }
    // The iterators a definition's text uses, in order; the substitutions
    // (define_subst) its attributes stand for as well, by their names.
    std::vector<const CompilerDef*> used(const CompilerDef& d, std::string_view text) const {
        std::vector<const CompilerDef*> out;
        auto note = [&](const CompilerDef* it) {
            if (it && it != &d && std::ranges::find(out, it) == out.end()) out.push_back(it);
        };
        for (size_t i = d.start; i < d.end && i < text.size();) {
            if (!std::isalnum(static_cast<u8>(text[i])) && text[i] != '_') {
                ++i;
                continue;
            }
            const size_t from = i;
            while (i < text.size() && (std::isalnum(static_cast<u8>(text[i])) || text[i] == '_')) ++i;
            const std::string_view w = text.substr(from, i - from);
            note(named(w, "_iterator"));
            if (from > 0 && text[from - 1] == '<' && i < text.size() && text[i] == '>') note(named(w, "define_subst_attr"));
        }
        return out;
    }
};

// Text with each <attr> and <ITERATOR:attr> put in, and (symbols) each
// iterator's own name its value. False: one could not be, left as it is.
bool substituted(const Iterators& its, const std::vector<const CompilerDef*>& used, const Values& now, std::string_view text, bool symbols, std::string* out) {
    bool all = true;
    out->clear();
    auto value = [&](std::string_view iterator) -> const std::string* {
        for (const auto& [name, v] : now)
            if (name == iterator) return &v;
        return nullptr;
    };
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (c == '<') {
            size_t e = i + 1;
            while (e < text.size() && (std::isalnum(static_cast<u8>(text[e])) || text[e] == '_' || text[e] == ':')) ++e;
            if (e < text.size() && text[e] == '>' && e > i + 1 && !std::isdigit(static_cast<u8>(text[i + 1]))) {
                std::string_view attr = text.substr(i + 1, e - i - 1), of;
                if (const size_t colon = attr.find(':'); colon != std::string_view::npos) of = attr.substr(0, colon), attr = attr.substr(colon + 1);
                std::string got;
                bool found = false;
                for (const CompilerDef* it : used) {
                    if (found || (!of.empty() && it->name != of)) continue;
                    const std::string* v = value(it->name);
                    if (!v) continue;
                    if (it->kind == "define_subst_attr") {  // (one substitution is on, or off, for all its attributes)
                        if (it->name != attr) continue;
                        for (const auto& [k, w] : it->values)
                            if (k == *v) got = w, found = true;
                    } else if (of == it->name && attr == it->name) {
                        got = *v, found = true;
                    } else {
                        found = its.attribute(attr, it->kind, *v, &got);
                    }
                }
                if (found) *out += got;
                else *out += text.substr(i, e + 1 - i), all = false;
                i = e + 1;
                continue;
            }
        }
        if (symbols && (std::isalnum(static_cast<u8>(c)) || c == '_')) {
            size_t e = i;
            while (e < text.size() && (std::isalnum(static_cast<u8>(text[e])) || text[e] == '_')) ++e;
            const std::string_view w = text.substr(i, e - i);
            const std::string* v = value(w);
            *out += v ? std::string_view(*v) : w;
            i = e;
            continue;
        }
        *out += c;
        ++i;
    }
    return all;
}

// Each set of values a definition's iterators take, in turn, `each` told
// (until it says no).
void copies(const Iterators& its, const std::vector<const CompilerDef*>& used, const std::function<bool(const Values&)>& each) {
    std::vector<std::vector<std::string>> all;
    Values now;
    for (const CompilerDef* it : used) {
        std::vector<std::string> v;
        if (it->kind == "define_subst_attr") {
            for (const auto& [k, w] : it->values) v.push_back(k);
        } else {
            v = its.values(*it);
        }
        if (v.empty()) v.emplace_back();
        now.emplace_back(it->name, v[0]);
        all.push_back(std::move(v));
    }
    // (Attributes of one substitution go on and off together.)
    auto together = [&] {
        for (size_t a = 0; a < used.size(); ++a)
            for (size_t b = a + 1; b < used.size(); ++b)
                if (used[a]->kind == "define_subst_attr" && used[b]->kind == "define_subst_attr" && used[a]->bases == used[b]->bases && now[a].second != now[b].second) return false;
        return true;
    };
    std::vector<size_t> at(all.size(), 0);
    while (true) {
        for (size_t k = 0; k < all.size(); ++k) now[k].second = all[k][at[k]];
        if (together() && !each(now)) return;
        size_t k = all.size();
        while (k > 0 && ++at[k - 1] == all[k - 1].size()) at[--k] = 0;
        if (k == 0) return;
    }
}

// The iterators a name itself has the attributes of (others make copies of
// one name, or none).
std::vector<const CompilerDef*> naming(const Iterators& its, const std::vector<const CompilerDef*>& used, std::string_view name) {
    std::vector<const CompilerDef*> out;
    for (size_t i = name.find('<'); i != std::string_view::npos; i = name.find('<', i + 1)) {
        const size_t e = name.find('>', i);
        if (e == std::string_view::npos) break;
        std::string_view attr = name.substr(i + 1, e - i - 1), of;
        if (const size_t colon = attr.find(':'); colon != std::string_view::npos) of = attr.substr(0, colon), attr = attr.substr(colon + 1);
        for (const CompilerDef* it : used) {
            if (!of.empty() && it->name != of) continue;
            std::string got;
            const std::vector<std::string> v = its.values(*it);
            const bool has = it->kind == "define_subst_attr" ? it->name == attr : (of == it->name && attr == of) || (!v.empty() && its.attribute(attr, it->kind, v[0], &got));
            if (!has) continue;
            if (std::ranges::find(out, it) == out.end()) out.push_back(it);
            break;
        }
    }
    return out;
}

std::vector<std::string> gccmd_made(const DefIndex& x, DefIndex::Ref r, size_t most) {
    const CompilerDef& d = x.at(r);
    if (d.name.empty()) return {};
    // (An attribute, a constraint: functions and enumerators named after them. Iterators and what stands for text make nothing of their own.)
    if (d.kind == "define_attr" || d.kind == "define_enum_attr") return {"attr_" + d.name, "get_attr_" + d.name, "HAVE_ATTR_" + d.name};
    if (d.kind.ends_with("_constraint")) return {"CONSTRAINT_" + d.name, "satisfies_constraint_" + d.name};
    if (d.kind == "constant" || d.kind.ends_with("_predicate")) return {d.name};
    static constexpr std::string_view kPatterns[] = {"define_insn", "define_expand", "define_insn_and_split", "define_insn_and_rewrite"};
    if (std::ranges::find(kPatterns, d.kind) == std::end(kPatterns)) return {};
    // ("@pred_mov<mode>": a name of its own as well, that takes the mode as an argument: code_for_pred_mov (mode).)
    const bool also = d.name[0] == '@';
    const std::string written = d.name.substr(also ? 1 : 0);
    if (written.find('<') == std::string::npos) return {written};
    const Iterators its{x};
    const std::vector<const CompilerDef*> used = naming(its, its.used(d, x.files[r.file].text), written);
    std::vector<std::string> out;
    std::set<std::string> seen;
    if (also) {
        std::string bare;
        for (size_t i = 0; i < written.size(); ++i) {
            const size_t e = written[i] == '<' ? written.find('>', i) : std::string::npos;
            if (e == std::string::npos) bare += written[i];
            else i = e;
        }
        if (seen.insert(bare).second) out.push_back(std::move(bare));
    }
    copies(its, used, [&](const Values& now) {
        std::string name;
        if (!substituted(its, used, now, written, false, &name)) {  // (an attribute not found: a part not known)
            std::string holed;
            for (size_t i = 0; i < name.size(); ++i) {
                const size_t e = name[i] == '<' ? name.find('>', i) : std::string::npos;
                if (e == std::string::npos) holed += name[i];
                else holed += kHole, i = e;
            }
            name = std::move(holed);
        }
        if (seen.insert(name).second) out.push_back(std::move(name));
        return out.size() < most;
    });
    return out;
}

std::string gccmd_expand(const DefIndex& x, DefIndex::Ref r, size_t most, size_t* count) {
    const CompilerDef& d = x.at(r);
    const DefFile& f = x.files[r.file];
    const Iterators its{x};
    const std::vector<const CompilerDef*> used = its.used(d, f.text);
    const std::string_view text = std::string_view(f.text).substr(d.start, d.end - d.start);
    std::string out;
    *count = 0;
    copies(its, used, [&](const Values& now) {
        if ((*count)++ >= most) return *count < 100000;
        std::string with, copy;
        for (size_t k = 0; k < now.size(); ++k) {
            const bool subst = used[k]->kind == "define_subst_attr";
            with += (with.empty() ? "" : ", ") + now[k].first + (subst ? now[k].second.empty() ? " off" : " on" : " = " + now[k].second);
        }
        substituted(its, used, now, text, true, &copy);
        out += (out.empty() ? "" : "\n") + (with.empty() ? std::string() : ";; " + with + "\n") + copy + "\n";
        return true;
    });
    return out;
}

// ---------------------------------------------------------------- builds

// A GCC build's gcc folder has a Makefile that names the machine description
// it reads: md_file=$(srcdir)/common.md $(srcdir)/config/riscv/riscv.md.
// (`dir`: the build's top, or its gcc folder itself.)
std::string gcc_md_file(const std::string& dir) {
    for (const char* sub : {"/gcc", ""}) {
        std::string make;
        const std::string at = dir + sub;
        if (!fs_read(at + "/Makefile", &make, 2u << 20)) continue;
        auto value = [&](std::string_view key) -> std::string {
            for (size_t i = make.find(key); i != std::string::npos; i = make.find(key, i + 1)) {
                if (i > 0 && make[i - 1] != '\n') continue;
                const size_t eq = make.find_first_not_of(" \t", i + key.size());
                if (eq == std::string::npos || make[eq] != '=') continue;
                return std::string(str_trim(std::string_view(make).substr(eq + 1, make.find('\n', eq) - eq - 1)));
            }
            return {};
        };
        std::string src = value("srcdir"), md = value("md_file");
        if (src.empty() || md.empty()) continue;
        md = md.substr(md.find_last_of(" \t") == std::string::npos ? 0 : md.find_last_of(" \t") + 1);
        if (md.starts_with("$(srcdir)")) md = src + md.substr(9);
        return def_real(md.starts_with('/') ? md : at + "/" + md);
    }
    return {};
}

bool gccmd_build_of(const std::string& dir, const std::string& source) {
    const std::string md = gcc_md_file(dir);
    // (common.md goes into every target's.)
    return !md.empty() && (parent_of(md) == parent_of(def_real(source)) || parent_of(parent_of(parent_of(md))) == parent_of(def_real(source)));
}

std::string gccmd_source_of(const std::string& generated, std::string_view text) {
    if (const std::string md = gcc_md_file(parent_of(generated)); !md.empty() && fs_kind(md) == 1) return md;
    // (No Makefile, only the file: the places written in it.)
    std::string common;
    for (const DefPlace& p : generated_places(kGccMdFormat, text)) {
        const std::string at = def_real(p.path.starts_with('/') ? p.path : parent_of(generated) + "/" + p.path);
        if (fs_kind(at) != 1) continue;
        if (path_base(at) != "common.md") return at;
        common = at;
    }
    return common;
}

}  // namespace

const DefFormat kGccMdFormat = {
    .name = "GCC machine description",
    .language = "gccmd",
    .ending = ".md",
    .comment = ";;",
    .read = read_gccmd,
    .made = gccmd_made,
    .prefixes = {"", "gen_", "CODE_FOR_", "HAVE_", "maybe_gen_", "maybe_code_for_", "code_for_"},
    .not_after = {},
    .include_in = {},
    .always = {"../../common.md"},
    .generated = {"insn-*.cc", "insn-*.h", "insn-*.c", "tm-preds.h", "tm-constrs.h"},
    .mark = "Generated automatically",
    .place_above = true,
    .build_of = gccmd_build_of,
    .source_of = gccmd_source_of,
    .expand = gccmd_expand,
    .tool = nullptr,
    .records = nullptr,
};

}  // namespace blit
