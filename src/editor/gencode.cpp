#include "gencode.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <tuple>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};
constexpr u32 kMostLines = 400;  // of code after one comment

bool digit(char c) { return c >= '0' && c <= '9'; }
bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

struct Language {
    std::string_view ending;
    std::string_view line;   // a comment to the line's end
    bool blocks;             // /* */
    bool braces;             // a function ends at a } in the first column
};
constexpr Language kLanguages[] = {
    {".c", "//", true, true},   {".h", "//", true, true},    {".cpp", "//", true, true},   {".cc", "//", true, true},     {".cxx", "//", true, true},
    {".hpp", "//", true, true}, {".v", "//", true, false},   {".sv", "//", true, false},   {".svh", "//", true, false},   {".vh", "//", true, false},
    {".vhd", "--", false, false}, {".vhdl", "--", false, false},
};

const Language* language(std::string_view path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string_view::npos) return nullptr;
    const std::string e = str_lower(path.substr(dot));
    for (const Language& l : kLanguages)
        if (l.ending == e) return &l;
    return nullptr;
}

// A line cut into its code and its comment.
struct Cut {
    std::string_view raw;
    std::string note;
    bool code = false;
};

std::vector<Cut> cut(std::string_view text, const Language& l) {
    std::vector<Cut> out;
    bool in = false;  // a /* */ still open
    for (const std::string_view full : str_split(text, '\n')) {
        const std::string_view s = str_trim_right(full);
        Cut c;
        c.raw = s;
        char quote = 0;
        for (size_t i = 0; i < s.size(); ++i) {
            if (in) {
                if (s.substr(i, 2) == "*/") in = false, ++i, c.note += ' ';
                else c.note += s[i];
                continue;
            }
            if (quote) {
                c.code = true;
                if (s[i] == '\\' && l.blocks) ++i;
                else if (s[i] == quote) quote = 0;
                continue;
            }
            if (s.substr(i, 2) == l.line) {
                c.note += s.substr(i + 2);
                break;
            }
            if (l.blocks && s.substr(i, 2) == "/*") {
                in = true, ++i;
                continue;
            }
            if (s[i] == '"' || (l.braces && s[i] == '\'')) quote = s[i];
            if (s[i] != ' ' && s[i] != '\t') c.code = true;
        }
        out.push_back(std::move(c));
    }
    return out;
}

// "S1" of "<S1>" at `at` (at: moved past it), or "".
std::string system_at(std::string_view s, size_t* at) {
    if (*at >= s.size() || s[*at] != '<') return {};
    const size_t end = s.find('>', *at);
    if (end == std::string_view::npos) return {};
    const std::string_view name = s.substr(*at + 1, end - *at - 1);
    if (name != "Root" && (name.size() < 2 || name[0] != 'S' || !std::ranges::all_of(name.substr(1), digit))) return {};
    *at = end + 1;
    return std::string(name);
}

bool whole(std::string_view s, size_t* at, u32* out) {
    const size_t from = *at;
    u64 v = 0;
    while (*at < s.size() && digit(s[*at]) && *at - from < 9) v = v * 10 + static_cast<u64>(s[(*at)++] - '0');
    *out = static_cast<u32>(v);
    return *at > from;
}

// A block's name as generated code has it: on one line, a slash in it twice.
std::string plain_name(std::string_view s) { return slx_one_line(std::string(s)); }
std::string slashed(const std::string& name) {
    std::string out;
    for (const char c : slx_one_line(name)) out += c == '/' ? std::string("//") : std::string(1, c);
    return out;
}

// The ways a generator says where a line is from, each looked for on its own.
using Found = std::vector<GenMark>;

// '<S1>/Kp' and <S1>/Kp; '<S2>:1:4'
void blocks_in(std::string_view s, Found* out) {
    for (size_t i = s.find('<'); i != std::string_view::npos; i = s.find('<', i + 1)) {
        size_t at = i;
        GenMark m;
        m.system = system_at(s, &at);
        if (m.system.empty() || at >= s.size()) continue;
        const bool quoted = i > 0 && s[i - 1] == '\'';
        const size_t end = quoted ? s.find('\'', at) : s.size();
        if (end == std::string_view::npos) continue;
        if (s[at] == '/') {
            m.name = plain_name(s.substr(at + 1, end - at - 1));
            if (m.name.empty()) continue;
        } else if (s[at] == ':') {
            u32 number = 0;
            if (!whole(s, &++at, &number)) continue;
            m.kind = GenMark::kInside;
            if (at < s.size() && s[at] == ':') whole(s, &++at, &m.line);
        } else {
            continue;
        }
        out->push_back(std::move(m));
        i = quoted ? end : s.size() - 1;
    }
}

// (':33'), (':33:4')
void numbers_in(std::string_view s, Found* out) {
    for (size_t i = s.find("(':"); i != std::string_view::npos; i = s.find("(':", i + 1)) {
        size_t at = i + 3;
        const size_t end = s.find('\'', at);
        u32 number = 0;
        if (end == std::string_view::npos || !whole(s, &at, &number)) continue;
        GenMark m;
        m.kind = GenMark::kNumber, m.name = std::to_string(number);
        out->push_back(std::move(m));
    }
}

// 'fir:4'
void functions_in(std::string_view s, Found* out) {
    for (size_t i = s.find('\''); i != std::string_view::npos; i = s.find('\'', i + 1)) {
        size_t at = i + 1;
        while (at < s.size() && word(s[at])) ++at;
        if (at == i + 1 || digit(s[i + 1]) || at >= s.size() || s[at] != ':') continue;
        GenMark m;
        m.kind = GenMark::kPlace, m.name = s.substr(i + 1, at - i - 1);
        if (!whole(s, &++at, &m.line) || at >= s.size() || s[at] != '\'') continue;
        out->push_back(std::move(m));
        i = at;
    }
}

// FILE:12 or FILE 12, up to one of `ends`; its line said again alone (":14:3") is of the same file.
void file_at(std::string_view s, char split, Found* out) {
    std::string file;
    for (std::string_view one : str_split(s, split)) {
        one = str_trim(one);
        size_t name = one.find_first_of(": ");
        while (name != std::string_view::npos && (name + 1 >= one.size() || !digit(one[name + 1]))) name = one.find_first_of(": ", name + 1);
        if (name == std::string_view::npos) continue;
        if (name > 0) file = one.substr(0, name);
        size_t at = name + 1;
        GenMark m;
        m.kind = GenMark::kPlace, m.name = file;
        if (!whole(one, &at, &m.line) || file.find('.') == std::string::npos) continue;
        out->push_back(std::move(m));
    }
}

// @[src/Fir.scala:12:3], @[Fir.scala 12:3, Bundle.scala 4:5]
void locators_in(std::string_view s, Found* out) {
    for (size_t i = s.find("@["); i != std::string_view::npos; i = s.find("@[", i + 1))
        if (const size_t end = s.find(']', i); end != std::string_view::npos) file_at(s.substr(i + 2, end - i - 2), ',', out);
}

// "fir.pyx":12
void quoted_in(std::string_view s, Found* out) {
    const size_t a = s.find('"'), b = a == std::string_view::npos ? a : s.find('"', a + 1);
    if (b == std::string_view::npos || b + 2 >= s.size() || s[b + 1] != ':' || !digit(s[b + 2])) return;
    file_at(std::string(s.substr(a + 1, b - a - 1)) + std::string(s.substr(b + 1)), '\0', out);
}

// (* src = "fir.py:12.3-12.9|top.py:4" *)
void attributes_in(std::string_view s, Found* out) {
    const size_t open = s.find("(*");
    const size_t src = open == std::string_view::npos ? open : s.find("src", open);
    const size_t a = src == std::string_view::npos ? src : s.find('"', src);
    const size_t b = a == std::string_view::npos ? a : s.find('"', a + 1);
    if (b != std::string_view::npos) file_at(s.substr(a + 1, b - a - 1), '|', out);
}

struct Way {
    void (*find)(std::string_view s, Found* out);
    bool raw;  // in the line as it is, not only in its comment
};
constexpr Way kWays[] = {{blocks_in, false}, {numbers_in, false}, {functions_in, false}, {locators_in, false}, {quoted_in, false}, {attributes_in, true}};

// "'<S1>' : 'plant/Controller'": which system is which.
bool listed(std::string_view s, std::map<std::string, std::string>* out) {
    const size_t q = s.find("'<");
    if (q == std::string_view::npos) return false;
    size_t at = q + 1;
    const std::string name = system_at(s, &at);
    if (name.empty() || at >= s.size() || s[at] != '\'') return false;
    at = s.find_first_not_of(' ', at + 1);
    if (at == std::string_view::npos || s[at] != ':') return false;
    at = s.find_first_not_of(' ', at + 1);
    if (at == std::string_view::npos || s[at] != '\'') return false;
    const size_t end = s.rfind('\'');
    if (end <= at) return false;
    (*out)[name] = plain_name(s.substr(at + 1, end - at - 1));
    return true;
}

// The model a file says it is made from: Simulink model 'plant', model "plant".
std::string model_said(std::string_view s) {
    for (const std::string_view lead : {std::string_view("model '"), std::string_view("model \"")})
        if (const size_t at = s.find(lead); at != std::string_view::npos)
            if (const size_t end = s.find(lead.back(), at + lead.size()); end != std::string_view::npos) return std::string(s.substr(at + lead.size(), end - at - lead.size()));
    return {};
}

std::string shown(std::string_view raw) {
    std::string t(str_trim(raw));
    if (t.size() > 90) t = t.substr(0, 90) + "\xE2\x80\xA6";
    return t;
}

std::string folder(const std::string& path) { return path.substr(0, path.rfind('/') == std::string::npos ? 0 : path.rfind('/')); }

bool header(std::string_view path) {
    const std::string e = str_lower(path.substr(std::min(path.rfind('.'), path.size())));
    return e == ".h" || e == ".hpp" || e == ".svh" || e == ".vh";
}

}  // namespace

bool gen_name(std::string_view path) { return language(path) != nullptr; }

bool gen_head(std::string_view head) {
    const std::string h = str_lower(head);
    for (const std::string_view said : {"generated", "code generation", "matlab coder", "hdl coder", "source path:"})
        if (h.find(said) != std::string::npos) return true;
    return false;
}

GenFile gen_read(const std::string& path, std::string_view text) {
    GenFile f;
    f.path = path;
    const Language* const l = language(path);
    if (!l) return f;
    const std::vector<Cut> lines = cut(text, *l);
    const u32 n = static_cast<u32>(lines.size());
    // (The code a comment stands over: from the first line of code under it to an empty line outside any brace, or the next that says where it is from.)
    std::vector<Found> found(n);
    std::vector<std::string> scopes = {{}};  // the systems its modules are made from, and which each line is in
    std::vector<size_t> scope_at(n);
    std::vector<char> starts(n);             // (a module's first line)
    bool module_due = false;
    for (u32 i = 0; i < n; ++i) {
        const Cut& c = lines[i];
        if (const size_t at = c.note.find("Source Path:"); at != std::string::npos) scopes.push_back(plain_name(std::string_view(c.note).substr(at + 12))), module_due = true;
        scope_at[i] = scopes.size() - 1;
        if (module_due && c.code) {
            const std::string_view code = str_trim_left(c.raw);
            const std::string first = str_lower(code.substr(0, code.find_first_of(" \t(")));
            if (first == "module" || first == "entity") starts[i] = 1, module_due = false;
        }
        if (!c.note.empty() && c.note.find("'<") != std::string::npos && listed(c.note, &f.systems)) continue;
        for (const Way& w : kWays) {
            if (w.raw) w.find(c.raw, &found[i]);
            else if (!c.note.empty()) w.find(c.note, &found[i]);
        }
        if (f.model.empty() && !c.note.empty()) f.model = model_said(c.note);
    }
    auto take = [&](GenMark m, u32 from, u32 to, bool aside) {
        m.from = from, m.to = std::max(from, to), m.aside = aside, m.scope = scopes[scope_at[from - 1]];
        u32 k = from;
        while (k <= m.to && !lines[k - 1].code) ++k;
        f.lines.push_back(shown(lines[(k <= m.to ? k : from) - 1].raw));
        f.marks.push_back(std::move(m));
    };
    for (u32 i = 0; i < n; ++i) {
        const Cut& c = lines[i];
        if (starts[i]) {
            GenMark m;
            m.kind = GenMark::kSystem, m.name = scopes[scope_at[i]];
            take(std::move(m), i + 1, i + 1, false);
        }
        if (found[i].empty() && (c.code || c.note.empty())) continue;
        if (c.code) {
            // Beside code: that line's, and the comment's own lines under it.
            u32 to = i + 1;
            Found all = std::move(found[i]);
            while (to < n && !lines[to].code && !lines[to].note.empty() && lines[i].raw.find("/*") != std::string_view::npos && lines[i].raw.find("*/") == std::string_view::npos) {
                std::ranges::move(found[to], std::back_inserter(all));
                const bool last = lines[to].raw.find("*/") != std::string_view::npos;
                ++to;
                if (last) break;
            }
            if (all.empty()) continue;
            // (An attribute is of the statement under it.)
            u32 end = to;
            auto attribute = [&](u32 k) { return str_trim_left(lines[k].raw).starts_with("(*") && lines[k].raw.ends_with("*)"); };
            if (attribute(i)) {
                while (end < n && attribute(end)) ++end;
                if (end < n && lines[end].code) ++end;
            }
            for (GenMark& m : all) {
                const bool declared = l->braces && m.kind != GenMark::kPlace;
                take(std::move(m), i + 1, end, declared);
            }
            i = to - 1;
            continue;
        }
        // A comment of its own: every line of it, then the code under it.
        u32 last = i, says = found[i].empty() ? n : i;
        Found all = std::move(found[i]);
        bool end_of = c.note.find("End of ") != std::string::npos;
        while (last + 1 < n && !lines[last + 1].code && !lines[last + 1].note.empty()) {
            ++last;
            end_of = end_of && lines[last].note.find("End of ") != std::string::npos;
            if (says == n && !found[last].empty()) says = last;
            std::ranges::move(found[last], std::back_inserter(all));
        }
        if (all.empty()) {
            i = last;
            continue;
        }
        if (end_of) {  // ("End of Switch: '<S1>/Sat'": all since that began is the block's)
            for (const GenMark& e : all)
                for (size_t k = f.marks.size(); k-- > 0;) {
                    GenMark& m = f.marks[k];
                    if (m.kind != e.kind || m.system != e.system || m.name != e.name || m.aside) continue;
                    m.to = last + 1;
                    break;
                }
            i = last;
            continue;
        }
        u32 at = last + 1;
        if (at < n && !lines[at].code && lines[at].note.empty()) ++at;
        const u32 from = at;
        int depth = 0;
        while (at < n && at < from + kMostLines) {
            const Cut& k = lines[at];
            if (!k.code && k.note.empty() && depth <= 0) break;
            if (!k.code && !found[at].empty()) break;
            if (l->braces && k.code) {
                int here = depth;
                int least = here;
                for (const char ch : k.raw) here += ch == '{' ? 1 : ch == '}' ? -1 : 0, least = std::min(least, here);
                if (least < 0) break;  // (the end of what it is in)
                depth = here;
            } else if (str_trim(k.raw) == "endmodule") {
                break;
            }
            ++at;
        }
        // (Comments that lead on to something else are not its.)
        while (at > from && !lines[at - 1].code) --at;
        const bool any = at > from;
        for (GenMark& m : all) take(std::move(m), says + 1, any ? at : last + 1, false);
        i = last;
    }
    return f;
}

GenLinks gen_links(const SlxModel& m, const SlxFlow& flow, const std::vector<GenFile>& files) {
    GenLinks out;
    std::map<std::string, size_t> by_sid, by_path;         // a block
    std::map<std::string, size_t> system_of;               // a system's path: which it is
    std::map<size_t, size_t> block_of;                     // a system: the block it is
    std::vector<std::map<std::string, size_t>> in(m.systems.size());  // a system's blocks by name
    std::map<std::string, size_t> system_id;
    for (size_t s = 0; s < m.systems.size(); ++s) {
        system_of[slx_one_line(m.systems[s].path)] = s, system_id[m.systems[s].id] = s;
    }
    for (size_t k = 0; k < flow.blocks.size(); ++k) {
        const SlxAt& at = flow.blocks[k];
        const SlxBlock& b = m.systems[at.system].blocks[at.block];
        by_sid[b.sid] = k, by_path[slx_path(m, at)] = k;
        in[at.system][slx_one_line(b.name)] = k;
        in[at.system][slashed(b.name)] = k;
        if (const auto s = system_id.find(b.system); !b.system.empty() && s != system_id.end()) block_of[s->second] = k;
    }
    auto system_at_path = [&](const std::string& path) {
        const auto s = system_of.find(path);
        return s == system_of.end() ? kNone : s->second;
    };
    const std::string name = slx_one_line(m.name);
    auto of_model = [&](const std::string& path) { return path == name || path.starts_with(name + "/"); };

    // C says which system is which once, in one of its folder's files.
    std::map<std::string, std::map<std::string, std::string>> lists;
    std::set<std::string> ours;
    for (const GenFile& f : files) {
        const auto root = f.systems.find("Root");
        if (f.model == m.name || (root != f.systems.end() && root->second == name)) ours.insert(folder(f.path));
        if (root != f.systems.end() && root->second == name)
            for (const auto& [k, v] : f.systems) lists[folder(f.path)][k] = v;
    }
    for (const GenFile& f : files) {
        const bool scoped = std::ranges::any_of(f.marks, [&](const GenMark& k) { return of_model(k.scope); });
        const bool c = ours.contains(folder(f.path)) && (f.model.empty() || f.model == m.name);
        if (!scoped && !c) continue;
        const std::map<std::string, std::string>& list = lists[folder(f.path)];
        // What a system's number stands for in this file: as listed, else the
        // system of the code around it, else (blocks of a system put into its
        // parent's code) the one under that which has the most of the names.
        std::map<std::pair<std::string, std::string>, size_t> known;
        auto system = [&](const GenMark& k) {
            const auto key = std::pair(k.scope, k.system);
            if (const auto it = known.find(key); it != known.end()) return it->second;
            size_t s = k.system == "Root" ? size_t{0} : kNone;
            if (const auto it = list.find(k.system); s == kNone && it != list.end()) s = system_at_path(it->second);
            else if (s == kNone && list.empty()) {
                std::set<std::string> names;
                for (const GenMark& o : f.marks)
                    if (o.kind == GenMark::kBlock && o.scope == k.scope && o.system == k.system) names.insert(o.name);
                const std::string top = k.scope.empty() ? name : k.scope;
                size_t best = 0, depth = kNone;
                for (const auto& [path, at] : system_of) {
                    if (path != top && !path.starts_with(top + "/")) continue;
                    const size_t has = static_cast<size_t>(std::ranges::count_if(names, [&](const std::string& nm) { return in[at].contains(nm); }));
                    const size_t deep = static_cast<size_t>(std::ranges::count(path, '/'));
                    if (has > best || (has == best && has && deep < depth)) best = has, depth = deep, s = at;
                }
            }
            if (s != kNone && s >= m.systems.size()) s = kNone;
            return known[key] = s;
        };
        ++out.files;
        std::vector<GenLinks::Line>& lines = out.by_file[f.path];
        for (size_t i = 0; i < f.marks.size(); ++i) {
            const GenMark& k = f.marks[i];
            size_t block = kNone;
            if (k.kind == GenMark::kBlock) {
                if (const size_t s = system(k); s != kNone)
                    if (const auto it = in[s].find(k.name); it != in[s].end()) block = it->second;
            } else if (k.kind == GenMark::kNumber) {
                if (const auto it = by_sid.find(k.name); it != by_sid.end()) block = it->second;
            } else if (k.kind == GenMark::kInside) {
                if (const size_t s = system(k); s != kNone)
                    if (const auto it = block_of.find(s); it != block_of.end()) block = it->second;
                // (A block whose code is all it has inside: its path is all there is.)
                if (const auto l = list.find(k.system); block == kNone && l != list.end())
                    if (const auto it = by_path.find(l->second); it != by_path.end()) block = it->second;
            } else if (k.kind == GenMark::kSystem) {
                if (const size_t s = system_at_path(k.name); s != kNone)
                    if (const auto it = block_of.find(s); it != block_of.end()) block = it->second;
            }
            if (block == kNone) continue;
            const GenPlace p{f.path, k.from, k.to, k.kind == GenMark::kInside ? k.line : 0, k.aside, f.lines[i]};
            std::vector<GenPlace>& all = out.of[block];
            if (!std::ranges::count(all, p)) all.push_back(p);
            lines.push_back({k.from, k.to, 0, block, k.aside});
        }
        // (Code after an empty line, or under a comment that says nothing: still the last one's, until another.)
        std::ranges::stable_sort(lines, {}, &GenLinks::Line::from);
        for (size_t i = 0; i < lines.size(); ++i) {
            size_t next = i + 1;
            while (next < lines.size() && lines[next].from <= lines[i].to) ++next;
            lines[i].end = std::min(lines[i].to + 40, next < lines.size() ? lines[next].from - 1 : ~u32{0});
        }
    }
    for (auto& [block, all] : out.of)
        std::ranges::stable_sort(all, {}, [](const GenPlace& p) { return std::tuple(p.aside || header(p.file), p.file, p.from); });
    return out;
}

size_t GenLinks::at(const std::string& file, u32 line, bool* near) const {
    *near = false;
    const auto it = by_file.find(file);
    if (it == by_file.end()) return kNone;
    const Line* best = nullptr;
    for (const Line& l : it->second)
        if (l.from <= line && line <= l.to && (!best || l.to - l.from < best->to - best->from)) best = &l;
    if (!best) {
        *near = true;
        for (const Line& l : it->second)
            if (!l.aside && l.to < line && line <= l.end) best = &l;
    }
    return best ? best->block : kNone;
}

bool gen_names(const std::string& name, std::string_view path) {
    const std::string_view base = path_base(path);
    if (name.find('.') == std::string::npos) return base.substr(0, base.rfind('.')) == name;  // (a function: its file's name)
    return path == name || (path.size() > name.size() && path.ends_with(name) && path[path.size() - name.size() - 1] == '/') || (name.starts_with("/") && path_base(name) == base);
}

std::vector<GenPlace> gen_from_line(const std::vector<GenFile>& files, const std::string& path, u32* line) {
    std::map<u32, std::vector<GenPlace>> of;
    for (const GenFile& f : files) {
        if (f.path == path) continue;
        for (size_t i = 0; i < f.marks.size(); ++i) {
            const GenMark& k = f.marks[i];
            if (k.kind != GenMark::kPlace || k.line > *line || !gen_names(k.name, path)) continue;
            of[k.line].push_back({f.path, k.from, k.to, k.line, k.aside, f.lines[i]});
        }
    }
    if (of.empty()) return {};
    *line = of.rbegin()->first;
    std::vector<GenPlace> out = std::move(of.rbegin()->second);
    std::ranges::stable_sort(out, {}, [](const GenPlace& p) { return std::tuple(p.aside || header(p.file), p.file, p.from); });
    return out;
}

bool gen_source_at(const GenFile& f, u32 line, std::string* name, u32* source_line) {
    const GenMark* best = nullptr;
    for (const GenMark& k : f.marks)
        if (k.kind == GenMark::kPlace && k.from <= line && line <= k.to && (!best || k.to - k.from <= best->to - best->from)) best = &k;
    if (!best)
        for (const GenMark& k : f.marks)
            if (k.kind == GenMark::kPlace && k.to < line && line <= k.to + 40) best = &k;
    if (!best) return false;
    *name = best->name, *source_line = best->line;
    return true;
}

}  // namespace blit
