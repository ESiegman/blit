// Why a build is slow (slowbuild.hpp): what each header costs, what a
// precompiled header and a unity build would save, and the page of it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <unordered_map>

#include "slowbuild.hpp"
#include "asm.hpp"
#include "cxxtext.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string whole(const std::string& path, const std::string& dir) {
    const std::filesystem::path p(path);
    return (p.is_absolute() ? p : std::filesystem::path(dir) / p).lexically_normal().string();
}

std::string_view leaf_of(std::string_view p) { return p.substr(p.find_last_of('/') + 1); }  // (npos + 1 is 0)

std::string_view ext_of(std::string_view p) {
    const std::string_view l = leaf_of(p);
    const size_t dot = l.find_last_of('.');
    return dot == std::string_view::npos ? std::string_view{} : l.substr(dot);
}

bool is_source(std::string_view p) {
    static constexpr std::string_view kExts[] = {".c", ".cc", ".cpp", ".cxx", ".c++", ".C", ".m", ".mm", ".cu", ".hip"};
    return std::ranges::find(kExts, ext_of(p)) != std::end(kExts);
}

bool is_launcher(std::string_view w) {
    static constexpr std::string_view kThem[] = {"ccache", "sccache", "distcc", "icecc", "buildcache"};
    return std::ranges::find(kThem, leaf_of(w)) != std::end(kThem);
}

// Options with a value in the next word that are the compile's own (what it
// writes), not the flags it shares.
bool names_output(std::string_view w) { return w == "-o" || w == "-MF" || w == "-MT" || w == "-MQ"; }

// A precompiled header by its name: what is made, or CMake's header for one.
bool pch_name(std::string_view w) { return w.ends_with(".pch") || w.ends_with(".gch") || leaf_of(w).starts_with("cmake_pch."); }

bool within(std::string_view path, const std::string& root) { return !root.empty() && path.size() > root.size() && path.starts_with(root) && path[root.size()] == '/'; }

}  // namespace

// ---------------------------------------------------------------- what was compiled

std::string build_target_of(std::string_view out) {
    // The innermost folder that says so: CMakeFiles/NAME.dir/, or NAME.p/ (Meson).
    std::string found;
    bool cmake = false;
    for (size_t at = 0; at < out.size();) {
        const size_t slash = out.find('/', at);
        if (slash == std::string_view::npos) break;
        const std::string_view part = out.substr(at, slash - at);
        if (cmake && part.ends_with(".dir")) return std::string(part.substr(0, part.size() - 4));
        if (part.ends_with(".p") && part.size() > 2) found = part.substr(0, part.size() - 2);
        cmake = part == "CMakeFiles";
        at = slash + 1;
    }
    return found;
}

bool compile_words(const std::vector<std::string>& words, std::string* source, std::string* out) {
    bool compiles = false;
    source->clear(), out->clear();
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w == "-c") compiles = true;
        else if (w == "-o" && i + 1 < words.size()) *out = words[++i];
        else if (w.starts_with("-o") && w.size() > 2 && out->empty() && is_source(w) == false && w.ends_with(".o")) *out = w.substr(2);
        else if (names_output(w)) ++i;
        else if (!w.starts_with('-') && i && is_source(w)) *source = w;
    }
    return compiles && !source->empty() && !out->empty();
}

std::vector<SlowUnit> slow_units(std::string_view commands, const std::vector<NinjaStep>& steps, const std::map<std::string_view, std::vector<std::string_view>>& deps,
                                 const std::string& dir, std::set<std::string>* files) {
    std::unordered_map<std::string_view, std::string_view> known;  // (a path as Ninja has it, to the whole one: most are read by most)
    const auto file_of = [&](std::string_view p) {
        const auto [it, fresh] = known.try_emplace(p);
        if (fresh) it->second = *files->insert(whole(std::string(p), dir)).first;
        return it->second;
    };
    std::map<std::string, const NinjaStep*> made;  // (by whole path: a database may name them so, or from its own folder)
    for (const NinjaStep& s : steps)
        for (const std::string& o : s.outs) made[whole(o, dir)] = &s;
    std::vector<SlowUnit> units;
    std::set<const NinjaStep*> had;
    for (CompileCommand& c : compile_commands_read(commands)) {
        std::string source, out;
        if (!compile_words(c.words, &source, &out)) continue;
        if (c.dir.empty()) c.dir = dir;
        const auto it = made.find(whole(out, c.dir));
        if (it == made.end() || !had.insert(it->second).second) continue;
        SlowUnit u;
        u.out = it->second->outs[0];
        u.source = whole(source, c.dir);
        u.dir = c.dir;
        u.seconds = static_cast<double>(it->second->ms()) / 1000;
        u.target = build_target_of(u.out);
        if (const auto d = deps.find(u.out); d != deps.end())
            for (const std::string_view f : d->second)
                if (const std::string_view p = file_of(f); p != u.source) u.reads.paths.push_back(p);
        std::ranges::sort(u.reads.paths);
        u.reads.paths.erase(std::ranges::unique(u.reads.paths).begin(), u.reads.paths.end());
        u.group = u.target + "\n" + std::string(ext_of(source)) + "\n" + u.dir;
        for (const std::string& w : probe_words(c.words, source)) u.group += "\n" + w;
        u.pch = std::ranges::any_of(c.words, [&](const std::string& w) { return w == "-include-pch" || (pch_name(w) && w != out && w != source); });
        u.makes_pch = pch_name(source) || pch_name(out);
        u.words = std::move(c.words);
        units.push_back(std::move(u));
    }
    // What a target's precompiled header read is read once, where it is
    // made: Ninja still has each file that uses it as reading all of it.
    for (const SlowUnit& maker : units) {
        if (!maker.makes_pch) continue;
        for (SlowUnit& u : units)
            if (u.pch && !u.makes_pch && u.target == maker.target) std::erase_if(u.reads.paths, [&](std::string_view p) { return pch_name(p) || maker.reads.contains(p); });
    }
    std::ranges::stable_sort(units, [](const SlowUnit& a, const SlowUnit& b) { return a.source < b.source; });
    return units;
}

// ---------------------------------------------------------------- its #include lines

std::map<std::string, FileUses> header_uses(const std::vector<SlowUnit>& units, const std::string& root, const std::function<bool(const std::string&, std::string*)>& read) {
    std::unordered_map<std::string_view, std::vector<std::string_view>> by_leaf;  // every file read, by its name
    std::map<std::string, const SlowUnit*> reader;                                  // each file, and a unit it is read in
    std::set<std::string_view> seen;
    for (const SlowUnit& u : units) {
        reader.emplace(u.source, &u);
        for (const std::string_view p : u.reads.paths) {
            if (!seen.insert(p).second) continue;
            by_leaf[leaf_of(p)].push_back(p);
            reader.emplace(std::string(p), &u);
        }
    }
    std::map<std::string, FileUses> uses;
    for (const auto& [file, unit] : reader) {
        std::string text;
        if (!read(file, &text)) continue;
        FileUses& of = uses[file];
        of.bytes = text.size();
        std::vector<HeaderUse>& mine = of.headers;
        const std::string here = file.substr(0, file.find_last_of('/'));
        for (const IncludeLine& inc : include_lines(text)) {
            const auto named = by_leaf.find(leaf_of(inc.name));
            if (named == by_leaf.end()) continue;  // (left out by an #if: no compile read it)
            const std::string beside = inc.angled ? std::string() : whole(inc.name, here), end = "/" + inc.name;
            std::string_view found;
            for (const std::string_view p : named->second) {
                if (p == beside) {
                    found = p;
                    break;
                }
                // (One this file's own compile read before another's of the same name; then the shortest: <vector>, not debug/vector.)
                if (!p.ends_with(end)) continue;
                const auto rank = [&](std::string_view q) { return std::pair(!unit->reads.contains(q), q.size()); };
                if (found.empty() || rank(p) < rank(found)) found = p;
            }
            if (found.empty() || found == file || std::ranges::any_of(mine, [&](const HeaderUse& h) { return h.path == found; })) continue;
            const std::string path(found);
            mine.push_back({inc.angled && !within(path, root) ? "<" + inc.name + ">" : "\"" + path + "\"", path});
        }
    }
    return uses;
}

// ---------------------------------------------------------------- how long the compiler takes

bool trace_compile_read(std::string_view text, const std::string& dir, TraceCompile* out) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root()["traceEvents"].is_array()) return false;
    struct Span {
        double ts = 0, dur = 0;
        std::string path;
    };
    std::vector<Span> spans;
    std::vector<std::pair<double, std::string>> open;  // (since Clang 19 a file's parse is an async pair, b and e)
    for (const json::Value e : doc.root()["traceEvents"]) {
        const std::string_view name = e["name"].str(), ph = e["ph"].str();
        const double ts = e["ts"].number(), dur = e["dur"].number();
        if (ph == "X" && name == "ExecuteCompiler") out->seconds = dur * 1e-6;
        else if (ph == "X" && name == "Frontend") out->front += dur * 1e-6;
        else if (ph == "X" && name == "Backend") out->back += dur * 1e-6;
        if (name != "Source") continue;
        if (ph == "X") spans.push_back({ts, dur, std::string(e["args"]["detail"].str())});
        else if (ph == "b" || ph == "B") open.emplace_back(ts, std::string(e["args"]["detail"].str()));
        else if ((ph == "e" || ph == "E") && !open.empty()) {
            spans.push_back({open.back().first, ts - open.back().first, std::move(open.back().second)});
            open.pop_back();
        }
    }
    if (out->seconds <= 0) out->seconds = out->front + out->back;
    // Each within the last begun that has not ended.
    std::ranges::stable_sort(spans, [](const Span& a, const Span& b) { return a.ts != b.ts ? a.ts < b.ts : a.dur > b.dur; });
    std::vector<size_t> stack;
    for (size_t i = 0; i < spans.size(); ++i) {
        const Span& s = spans[i];
        while (!stack.empty() && spans[stack.back()].ts + spans[stack.back()].dur < s.ts + s.dur) stack.pop_back();
        out->sources.push_back({whole(s.path, dir), s.dur * 1e-6, stack.empty() ? -1 : static_cast<i32>(stack.back())});
        stack.push_back(i);
    }
    return out->seconds > 0;
}

namespace {

// In a table's cell, as code (a | would end the cell).
std::string cell(std::string s) {
    for (size_t at = s.find('|'); at != std::string::npos; at = s.find('|', at + 2)) s.insert(at, 1, '\\');
    return "`" + s + "`";
}

constexpr PchWay kPchWays[] = {
    {"GCC", ".gch", "-include", false},
    {"Clang", ".pch", "-include-pch", true},
};

}  // namespace

const PchWay* pch_way(std::string_view program, std::string_view version) {
    const std::string_view name = leaf_of(program);
    if (name.find("clang") != std::string_view::npos || version.find("clang version") != std::string_view::npos) return &kPchWays[1];
    if (name.starts_with("gcc") || name.starts_with("g++") || name.find("-gcc") != std::string_view::npos || name.find("-g++") != std::string_view::npos ||
        version.find("Free Software Foundation") != std::string_view::npos)
        return &kPchWays[0];
    return nullptr;
}

std::string compiler_said(std::string_view output) {
    for (size_t at = 0; at < output.size();) {
        const size_t end = std::min(output.find('\n', at), output.size());
        std::string_view line = output.substr(at, end - at);
        at = end + 1;
        size_t from = std::string_view::npos;
        for (const std::string_view mark : {"warning: ", "error: "})
            if (const size_t m = line.find(mark); m != std::string_view::npos) from = std::min(from, m + mark.size());
        if (from == std::string_view::npos || line.find(kPchNotUsed) != std::string_view::npos) continue;
        line = line.substr(from);
        while (line.ends_with(' ') || line.ends_with('\r')) line.remove_suffix(1);
        if (const size_t option = line.rfind(" [-W"); option != std::string_view::npos && line.ends_with(']')) line = line.substr(0, option);
        const size_t slash = line.substr(0, line.find(' ')).rfind('/');
        return std::string(slash == std::string_view::npos ? line : line.substr(slash + 1));
    }
    return {};
}

std::vector<std::string> probe_words(const std::vector<std::string>& words, const std::string& source) {
    std::vector<std::string> out;
    size_t first = 0;
    while (first + 1 < words.size() && is_launcher(words[first])) ++first;
    for (size_t i = first; i < words.size(); ++i) {
        const std::string& w = words[i];
        // (Clang's own options come through -Xclang, a word at a time.)
        const auto next = [&](size_t n) { return i + n < words.size() ? std::string_view(words[i + n]) : std::string_view{}; };
        if (w == "-Xclang" && (next(1) == "-include-pch" || (next(1) == "-include" && pch_name(next(3))))) {
            i += 3;
            continue;
        }
        if (names_output(w) || w == "-include-pch" || (w == "-include" && pch_name(next(1)))) {
            ++i;
            continue;
        }
        if (w == source || w == "-c" || w == "-MD" || w == "-MMD" || w == "-MP" || w == "-MG" || (w.starts_with("-o") && w.size() > 2) || w.starts_with("-MF") || w.starts_with("-MT") ||
            w.starts_with("-MQ") || w.starts_with("-Wp,-M") || w.starts_with("-ftime-") || w.starts_with("-flto") || w.starts_with("-Werror") || w.starts_with("-fdiagnostics-color") ||
            w.starts_with("-fcolor-diagnostics") || w == "-save-temps" || w.starts_with("-save-temps=") || w == "--coverage" || w == "-ftest-coverage" || w == "-fsave-optimization-record")
            continue;
        // (CMake's C++20 module scan: a map of its own for each source.)
        if (w.starts_with("-fmodule-mapper=") || w.starts_with("-fdeps-") || w == "-fmodules-ts" || (w.starts_with('@') && w.ends_with(".modmap"))) continue;
        out.push_back(w);
    }
    if (!out.empty()) out.emplace_back("-w");
    return out;
}

std::string probe_ext(const std::string& source) {
    const std::string_view e = ext_of(source);
    return e.empty() ? ".cpp" : std::string(e);
}

// ---------------------------------------------------------------- what it comes to

double SlowBuild::compiling() const {
    double s = 0;
    for (const SlowUnit& u : units) s += u.seconds;
    return s;
}

double SlowBuild::at_once() const {
    return path.wall ? std::max(1.0, static_cast<double>(path.work) / static_cast<double>(path.wall)) : 1.0;
}

namespace {

void sort_headers(std::vector<HeaderCost>* h) {
    std::ranges::stable_sort(*h, [](const HeaderCost& a, const HeaderCost& b) { return a.all() > b.all(); });
}

// The headers the project's files name, each with how many compiles read it.
std::vector<HeaderCost> named_headers(const SlowBuild& b) {
    std::unordered_map<std::string_view, u32> files;
    for (const SlowUnit& u : b.units)
        if (!u.makes_pch)
            for (const std::string_view p : u.reads.paths) ++files[p];
    std::map<std::string, HeaderCost> by;
    for (const auto& [file, uses] : b.uses) {
        if (!within(file, b.root)) continue;
        for (const HeaderUse& u : uses.headers) {
            const auto n = files.find(u.path);
            if (n == files.end()) continue;
            HeaderCost& h = by[u.path];
            h.path = u.path, h.spelled = u.spelled, h.outside = !within(u.path, b.root), h.files = n->second;
        }
    }
    std::vector<HeaderCost> out;
    for (auto& [path, h] : by) out.push_back(std::move(h));
    return out;
}

// Every header a file reaches, itself left out.
std::set<std::string> reached(const SlowBuild& b, const std::string& from) {
    std::set<std::string> seen;
    std::vector<const std::string*> todo{&from};
    while (!todo.empty()) {
        const auto it = b.uses.find(*todo.back());
        todo.pop_back();
        if (it == b.uses.end()) continue;
        for (const HeaderUse& u : it->second.headers)
            if (u.path != from)
                if (const auto [at, fresh] = seen.insert(u.path); fresh) todo.push_back(&*at);
    }
    return seen;
}

struct Group {
    std::vector<const SlowUnit*> units;
    double seconds = 0;
    std::string name() const {
        if (!units[0]->target.empty()) return units[0]->target;
        return std::string(leaf_of(units[0]->source)) + " and " + std::to_string(units.size() - 1) + " more";
    }
};

bool is_unity(const SlowUnit& u) {
    const std::string_view l = leaf_of(u.source);
    return (l.starts_with("unity_") && u.source.find("/Unity/") != std::string::npos) || l.find("-unity") != std::string_view::npos;  // (CMake's, Meson's)
}

// The units compiled alike, those that took the longest first: three
// groups at most, of three files or more.
std::vector<Group> groups_of(const SlowBuild& b) {
    std::map<std::string_view, Group> by;
    for (const SlowUnit& u : b.units) {
        if (u.makes_pch) continue;
        Group& g = by[u.group];
        g.units.push_back(&u);
        g.seconds += u.seconds;
    }
    std::vector<Group> out;
    for (auto& [key, g] : by)
        if (g.units.size() >= 3 || std::ranges::any_of(g.units, [](const SlowUnit* u) { return is_unity(*u); })) out.push_back(std::move(g));
    std::ranges::stable_sort(out, [](const Group& a, const Group& c) { return a.seconds > c.seconds; });
    if (out.size() > 3) out.resize(3);
    return out;
}

// What to put in a group's precompiled header: the headers from outside
// the project that half its files read, and the project's own that three in
// four do (a change to one compiles nearly all of them again as it is);
// not those another of them brings; the costliest twelve.
std::vector<const HeaderCost*> pch_headers(const SlowBuild& b, const Group& g) {
    std::vector<std::pair<const HeaderCost*, size_t>> in;
    for (const HeaderCost& h : b.headers) {
        size_t n = 0;
        for (const SlowUnit* u : g.units) n += u->reads.contains(h.path);
        if (h.each > 0 && (h.outside ? n * 2 >= g.units.size() : n * 4 >= g.units.size() * 3)) in.emplace_back(&h, n);
    }
    std::set<std::string> brought;
    for (const auto& [h, n] : in)
        if (!brought.contains(h->path)) brought.merge(reached(b, h->path));
    std::erase_if(in, [&](const auto& x) { return brought.contains(x.first->path); });
    std::ranges::stable_sort(in, [](const auto& x, const auto& y) { return x.first->each * static_cast<double>(x.second) > y.first->each * static_cast<double>(y.second); });
    if (in.size() > 12) in.resize(12);
    std::ranges::stable_sort(in, [](const auto& x, const auto& y) { return x.first->outside > y.first->outside; });
    std::vector<const HeaderCost*> out;
    for (const auto& [h, n] : in) out.push_back(h);
    return out;
}

}  // namespace

bool slow_headers_traced(SlowBuild* b) {
    if (b->traces.empty() || b->traces.size() * 2 <= b->units.size()) return false;
    // Each header the project's files name, by what was read within it: a
    // project header's own time is without the headers it names, one from
    // outside is taken whole, with what it reads outside.
    struct Sum {
        double each = 0, own = 0;
        u32 files = 0;
    };
    std::map<std::string, Sum> by;
    for (const auto& [out, t] : b->traces) {
        const size_t n = t.sources.size();
        std::vector<bool> named(n);
        std::vector<double> own(n);
        for (size_t i = 0; i < n; ++i) {
            const i32 in = t.sources[i].in;
            const bool from_project = in < 0 || within(t.sources[static_cast<size_t>(in)].path, b->root);
            named[i] = from_project || within(t.sources[i].path, b->root);
            own[i] = t.sources[i].seconds;
        }
        for (size_t i = 0; i < n; ++i) {
            if (!named[i]) continue;
            for (i32 in = t.sources[i].in; in >= 0; in = t.sources[static_cast<size_t>(in)].in)
                if (named[static_cast<size_t>(in)]) {
                    own[static_cast<size_t>(in)] -= t.sources[i].seconds;
                    break;
                }
        }
        std::map<std::string_view, std::pair<double, double>> here;  // (a file read twice counts as one)
        for (size_t i = 0; i < n; ++i)
            if (named[i]) here[t.sources[i].path].first += t.sources[i].seconds, here[t.sources[i].path].second += std::max(0.0, own[i]);
        for (const auto& [path, s] : here) {
            Sum& x = by[std::string(path)];
            x.each += s.first, x.own += s.second, ++x.files;
        }
    }
    b->headers.clear();
    std::map<std::string, std::string> spelled;
    for (const auto& [file, uses] : b->uses)
        if (within(file, b->root))
            for (const HeaderUse& u : uses.headers) spelled[u.path] = u.spelled;
    for (const auto& [path, s] : by) {
        const auto sp = spelled.find(path);
        b->headers.push_back({path, sp == spelled.end() ? "\"" + path + "\"" : sp->second, s.files, s.each / s.files, s.own / s.files, !within(path, b->root)});
    }
    sort_headers(&b->headers);
    b->by_trace = true;
    return true;
}

void slow_build_time(SlowBuild* b, SlowTimer& t) {
    b->timed = true;
    // The compiler's own start, for each group's flags (the lower of two).
    std::map<std::string, double> starts;
    const auto start_of = [&](const SlowUnit& u) {
        const auto it = starts.find(u.group);
        if (it != starts.end()) return it->second;
        const double one = t.read(u, {}), two = t.read(u, {});
        return starts[u.group] = one < 0 || two < 0 ? std::max(one, two) : std::min(one, two);
    };
    const auto read = [&](const SlowUnit& u, const std::vector<std::string>& includes) {  // (less the start; negative: it does not compile)
        const double base = start_of(u), all = base < 0 ? -1 : t.read(u, includes);
        return all < 0 ? -1 : std::max(0.0, all - base);
    };

    if (!b->by_trace) {
        std::vector<HeaderCost> all = named_headers(*b);
        // Those that may cost the most first: by all the text each brings,
        // for as many files as read it.
        std::map<std::string, double> weight;
        const auto bytes = [&](const std::string& path) {
            const auto it = b->uses.find(path);
            return it == b->uses.end() ? 0.0 : static_cast<double>(it->second.bytes);
        };
        for (const HeaderCost& h : all) {
            double text = bytes(h.path);
            for (const std::string& p : reached(*b, h.path)) text += bytes(p);
            weight[h.path] = text * h.files;
        }
        std::ranges::stable_sort(all, [&](const HeaderCost& x, const HeaderCost& y) { return weight[x.path] > weight[y.path]; });
        const auto like = [&](const HeaderCost& h) -> const SlowUnit& { return *std::ranges::find_if(b->units, [&](const SlowUnit& u) { return !u.makes_pch && u.reads.contains(h.path); }); };
        constexpr size_t kMost = 80, kApart = 15;
        std::vector<HeaderCost> got;
        for (size_t i = 0; i < all.size(); ++i) {
            if (i >= kMost || t.enough(0.5)) {
                b->untimed = all.size() - i;
                break;
            }
            HeaderCost& h = all[i];
            t.doing("header " + std::to_string(i + 1) + " of " + std::to_string(std::min(all.size(), kMost)));
            h.each = read(like(h), {h.spelled});
            if (h.each < 0) b->alone.push_back(h.path);
            else h.own = h.each, got.push_back(std::move(h));
        }
        // The costliest once more, and the lower taken: one held up while it
        // was timed would top the list.
        sort_headers(&got);
        for (size_t i = 0; i < got.size() && i < 10 && !t.enough(0.6); ++i)
            if (const double again = read(like(got[i]), {got[i].spelled}); again >= 0) got[i].each = got[i].own = std::min(got[i].each, again);
        // A project header's own time: it, less the headers it names read
        // without it (timed for the costliest; else the dearest of them).
        std::map<std::string, double> each;
        for (const HeaderCost& h : got) each[h.path] = h.each;
        sort_headers(&got);
        size_t apart = 0;
        for (HeaderCost& h : got) {
            const auto it = b->uses.find(h.path);
            if (h.outside || it == b->uses.end() || it->second.headers.empty()) continue;
            double names = -1;
            if (apart < kApart && !t.enough(0.65)) {
                ++apart;
                std::vector<std::string> spelled;
                for (const HeaderUse& u : it->second.headers) spelled.push_back(u.spelled);
                names = read(like(h), spelled);
            }
            if (names < 0)
                for (const HeaderUse& u : it->second.headers)
                    if (const auto e = each.find(u.path); e != each.end()) names = std::max(names, e->second);
            h.own = std::max(0.0, h.each - std::max(names, 0.0));
        }
        sort_headers(&got);
        b->headers = std::move(got);
    }

    for (const Group& g : groups_of(*b)) {
        const SlowUnit& like = *g.units[0];
        const double n = static_cast<double>(g.units.size());
        PchAdvice p;
        p.target = g.name(), p.units = g.units.size(), p.seconds = g.seconds;
        const std::vector<const HeaderCost*> in = pch_headers(*b, g);
        if (like.pch) {
            p.has = true;
        } else if (in.empty()) {
            p.no = "no header is read by enough of its files";
        } else if (t.enough(1)) {
            p.no = "there was no time left to time one";
        } else {
            t.doing("a precompiled header for " + p.target);
            std::vector<std::string> spelled;
            double weight = 0;
            for (const HeaderCost* h : in) {
                spelled.push_back(h->spelled);
                p.headers.push_back(h->spelled.starts_with('<') ? h->spelled : h->path);
                weight += h->each;
            }
            p.read = read(like, spelled);
            if (p.read < 0) p.no = "its headers do not compile together";
            else if (std::string why; !t.precompiled(like, spelled, &p.make, &p.load, &why)) p.no = "the compiler did not make one that it could use" + (why.empty() ? "" : " (" + cell(why) + ")");
            else {
                p.load = std::max(0.0, p.load - start_of(like));
                p.saved = -p.make - n * p.load;
                for (const SlowUnit* u : g.units) {
                    double part = 0;
                    for (const HeaderCost* h : in)
                        if (u->reads.contains(h->path)) part += h->each;
                    p.saved += p.read * part / weight;
                }
            }
        }
        b->pch.push_back(std::move(p));

        UnityAdvice y;
        y.target = g.name(), y.units = g.units.size(), y.seconds = g.seconds, y.batch = 8;  // (CMake's own UNITY_BUILD_BATCH_SIZE)
        y.batches = (y.units + y.batch - 1) / y.batch;
        if (is_unity(like)) {
            y.has = true;
        } else if (t.enough(1)) {
            y.no = "there was no time left to time it";
        } else {
            // The headers of its first files, read by each on its own and
            // by all of them as one: what a file saves by being one of several.
            double apart = 0;
            size_t merged = 0;
            std::vector<std::string> together;
            for (size_t i = 0; i < g.units.size() && i < y.batch; ++i) {
                t.doing("a unity build of " + y.target + ", file " + std::to_string(i + 1));
                const auto it = b->uses.find(g.units[i]->source);
                std::vector<std::string> spelled;
                if (it != b->uses.end())
                    for (const HeaderUse& u : it->second.headers)
                        if (g.units[i]->reads.contains(u.path)) spelled.push_back(u.spelled);  // (not what its precompiled header brings)
                const double s = t.read(*g.units[i], spelled);
                if (s < 0) continue;  // (it defines what they need before them)
                apart += s, ++merged;
                for (std::string& h : spelled)
                    if (std::ranges::find(together, h) == together.end()) together.push_back(std::move(h));
            }
            const double one = merged > 1 ? t.read(like, together) : -1;
            if (one < 0) y.no = "its files' headers do not compile together";
            else y.saved = std::max(0.0, apart - one) / static_cast<double>(merged - 1) * static_cast<double>(y.units - y.batches);
        }
        b->unity.push_back(std::move(y));
    }
}

// ---------------------------------------------------------------- the page

namespace {

std::string secs(double s) {
    char t[48];
    if (s < 0.9995) std::snprintf(t, sizeof t, "%.0f ms", s * 1000);
    else if (s < 59.95) std::snprintf(t, sizeof t, "%.1f s", s);
    else std::snprintf(t, sizeof t, "%lld min %lld s", std::llround(s) / 60, std::llround(s) % 60);
    return t;
}
std::string ms_text(double ms) { return secs(ms / 1000); }

std::string times_text(double x) {
    char t[32];
    std::snprintf(t, sizeof t, "%.1f", x);
    return t;
}

std::string count_text(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string ago(i64 then, i64 now) {
    const i64 s = std::max<i64>(now - then, 0);
    if (s < 90) return "just now";
    if (s < 5400) return std::to_string(s / 60) + " min ago";
    if (s < 48 * 3600) return std::to_string(s / 3600) + " h ago";
    return std::to_string(s / 86400) + " days ago";
}

std::string shown(const SlowBuild& b, const std::string& path) { return within(path, b.root) ? path.substr(b.root.size() + 1) : path; }

// The file an object was made from, as it is shown (the object, where no command says).
std::string source_shown(const SlowBuild& b, const std::string& out) {
    const auto u = std::ranges::find_if(b.units, [&](const SlowUnit& x) { return x.out == out; });
    return u == b.units.end() ? out : shown(b, u->source);
}

std::string header_name(const SlowBuild& b, const HeaderCost& h) { return h.outside && h.spelled.starts_with('<') ? h.spelled : shown(b, h.path); }

// How a build system is told to use each.
struct BuildSystem {
    std::string_view key;
    std::string (*pch)(const SlowBuild&, const PchAdvice&);
    std::string (*unity)(const SlowBuild&, const UnityAdvice&);
};

std::string header_lines(const SlowBuild& b, const PchAdvice& p) {
    std::string t;
    for (const std::string& h : p.headers) t += "#include " + (h.starts_with('<') ? h : "\"" + shown(b, h) + "\"") + "\n";
    return t;
}

constexpr BuildSystem kBuildSystems[] = {
    {"cmake",
     [](const SlowBuild& b, const PchAdvice& p) {
         std::string t = "```cmake\ntarget_precompile_headers(" + p.target + " PRIVATE";
         for (const std::string& h : p.headers) t += "\n    " + (h.starts_with('<') ? h : within(h, b.root) ? "\"${PROJECT_SOURCE_DIR}/" + shown(b, h) + "\"" : "\"" + h + "\"");
         return t + ")\n```\n";
     },
     [](const SlowBuild&, const UnityAdvice& u) { return "```cmake\nset_target_properties(" + u.target + " PROPERTIES UNITY_BUILD ON)\n```\n"; }},
    {"meson",
     [](const SlowBuild& b, const PchAdvice& p) {
         return "In `pch/" + p.target + "_pch.hpp`, named by the target's `cpp_pch: 'pch/" + p.target + "_pch.hpp'` (`c_pch` for C):\n\n```cpp\n" + header_lines(b, p) + "```\n";
     },
     [](const SlowBuild& b, const UnityAdvice&) { return "```sh\nmeson configure " + (within(b.dir, b.root) ? shown(b, b.dir) : b.dir) + " -Dunity=on\n```\n"; }},
    {"",
     [](const SlowBuild& b, const PchAdvice& p) {
         return "A header of these, compiled once with the target's flags and used by each of its files (`-include`, or Clang's `-include-pch`):\n\n```cpp\n" + header_lines(b, p) + "```\n";
     },
     [](const SlowBuild&, const UnityAdvice&) { return std::string("A source that `#include`s several of the target's, compiled in their place.\n"); }},
};

const BuildSystem& system_of(const SlowBuild& b) {
    for (const BuildSystem& s : kBuildSystems)
        if (s.key == b.system) return s;
    return kBuildSystems[std::size(kBuildSystems) - 1];
}

std::string saves(const SlowBuild& b, double s) {
    std::string t = "about " + secs(s) + " of compiling";
    if (b.at_once() >= 1.5) t += ", " + secs(s / b.at_once()) + " on the clock with " + times_text(b.at_once()) + " steps at once";
    return t;
}

// The page's tables with their columns lined up: it is read as it is written.
std::string lined_up(std::string_view page) {
    using Row = std::vector<std::string>;
    const auto columns = [](std::string_view s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })); };
    std::string out;
    std::vector<Row> rows;  // (of the table being read: its header, its line of dashes, its body)
    const auto put = [&] {
        std::vector<size_t> wide;
        for (size_t r = 0; r < rows.size(); ++r)
            for (size_t c = 0; c < rows[r].size(); ++c) {
                if (c >= wide.size()) wide.push_back(3);
                if (r != 1) wide[c] = std::max(wide[c], columns(rows[r][c]));
            }
        for (size_t r = 0; r < rows.size(); ++r) {
            out += "|";
            for (size_t c = 0; c < rows[r].size(); ++c) {
                const bool right = rows.size() > 1 && c < rows[1].size() && rows[1][c].ends_with(':');
                const std::string& cell = rows[r][c];
                if (r == 1) out += " " + std::string(wide[c] - right, '-') + (right ? ":" : "") + " |";
                else out += " " + (right ? std::string(wide[c] - columns(cell), ' ') + cell : cell + std::string(wide[c] - columns(cell), ' ')) + " |";
            }
            out += "\n";
        }
        rows.clear();
    };
    for (size_t at = 0; at < page.size();) {
        const size_t end = std::min(page.find('\n', at), page.size());
        const std::string_view line = page.substr(at, end - at);
        at = end + 1;
        if (!line.starts_with('|')) {
            put();
            out += std::string(line) + "\n";
            continue;
        }
        Row row;
        for (size_t from = 1, i = 1; i < line.size(); ++i) {
            if (line[i] == '\\') ++i;  // (a cell's own |)
            else if (line[i] == '|') {
                std::string_view cell = line.substr(from, i - from);
                while (cell.starts_with(' ')) cell.remove_prefix(1);
                while (cell.ends_with(' ')) cell.remove_suffix(1);
                row.emplace_back(cell);
                from = i + 1;
            }
        }
        rows.push_back(std::move(row));
    }
    put();
    return out;
}

// Worth doing: half a second, and a twentieth of the time the target takes to compile.
template <typename Advice> bool worth(const Advice& a) { return a.saved >= 0.5 && a.saved * 20 >= a.seconds; }

}  // namespace

std::string slow_build_markdown(const SlowBuild& b, i64 now) {
    std::string t = "# What makes the build slow\n\n";
    const double compiling = b.compiling();
    const std::string dir = within(b.dir, b.root) ? shown(b, b.dir) : b.dir;
    t += "The last build in " + cell(dir) + " ran " + count_text(b.path.ran, "step", "steps") + " in " + ms_text(static_cast<double>(b.path.wall)) + ", " +
         ms_text(static_cast<double>(b.path.work)) + " of work with up to " + std::to_string(b.path.jobs) + " at once. Its " + count_text(b.units.size(), "file takes ", "files take ") + secs(compiling) + " to compile in all.\n\n";

    // What matters most, a line each.
    if (!b.headers.empty() && b.headers[0].all() > 0) {
        const HeaderCost& h = b.headers[0];
        t += "- **Slowest header:** " + cell(header_name(b, h)) + " takes " + secs(h.own) + " in each of " + count_text(h.files, "file", "files") + ", " + secs(h.all()) + " in all.\n";
    }
    if (b.graph && !b.path.steps.empty()) {
        const double part = b.path.wall ? static_cast<double>(b.path.ms) / static_cast<double>(b.path.wall) : 0;
        t += "- **Critical path:** " + ms_text(static_cast<double>(b.path.ms)) + " in " + (b.path.steps.size() == 1 ? std::string("one step") : std::to_string(b.path.steps.size()) + " steps that wait for each other") + ". " +
             (part >= 0.8 ? "It is what the build waits for: more jobs would not make it faster, a shorter path would.\n"
                          : "The rest of the time went to work that did not fit beside it: more jobs, or less to compile, would make it faster.\n");
    }
    if (b.growth.all > 1 || !b.growth.files.empty()) {
        t += "- **Got slower:** ";
        if (b.growth.all > 1) t += "every file takes " + times_text(b.growth.all) + " times as long since " + cell(b.growth.all_commit.substr(0, 10));
        if (!b.growth.files.empty()) {
            const CompileGrowth::File& f = b.growth.files[0];
            t += (b.growth.all > 1 ? ", and " : "") + cell(source_shown(b, f.out)) + " went from " + ms_text(f.before) + " to " + ms_text(f.now) + " at " + cell(f.commit.substr(0, 10));
        }
        t += ".\n";
    }
    {
        const PchAdvice* p = nullptr;
        const UnityAdvice* u = nullptr;
        for (const PchAdvice& x : b.pch)
            if (!p || x.saved > p->saved) p = &x;
        for (const UnityAdvice& x : b.unity)
            if (!u || x.saved > u->saved) u = &x;
        if (p && p->saved >= (u ? u->saved : 0) && worth(*p)) t += "- **Would save the most:** a precompiled header for " + cell(p->target) + ", " + saves(b, p->saved) + ".\n";
        else if (u && worth(*u)) t += "- **Would save the most:** a unity build of " + cell(u->target) + ", " + saves(b, u->saved) + ".\n";
    }
    for (const std::string& n : b.notes) t += "- " + n + "\n";

    t += "\n## Headers\n\n";
    if (!b.timed && !b.by_trace) {
        t += "Timing them with the compiler\xE2\x80\xA6\n";
    } else if (b.headers.empty()) {
        t += "None could be timed.\n";
    } else {
        t += b.by_trace ? "As Clang timed them while it built (`-ftime-trace`). A header's own time leaves out the headers it includes that are listed here too.\n\n"
                        : "As " + (b.compiler.empty() ? std::string("the compiler") : b.compiler) +
                              " takes to read each alone, with its files' flags, less its own start. A header's own time leaves out what it includes. What two system headers share counts in both.\n\n";
        t += "| Header | Files | Its own | With its includes | Its own in all |\n|---|--:|--:|--:|--:|\n";
        for (size_t i = 0; i < b.headers.size() && i < 15; ++i) {
            const HeaderCost& h = b.headers[i];
            if (h.all() < 0.001) break;
            t += "| " + cell(header_name(b, h)) + " | " + std::to_string(h.files) + " | " + secs(h.own) + " | " + secs(h.each) + " | " + secs(h.all()) + " |\n";
        }
        if (b.untimed) t += "\nThe " + count_text(b.untimed, "header", "headers") + " that bring the least text for the files that read them were not timed, to be done in a minute.\n";
        if (!b.alone.empty()) {
            t += "\nNot timed, as they do not compile alone: ";
            for (size_t i = 0; i < b.alone.size() && i < 8; ++i) t += (i ? ", " : "") + cell(shown(b, b.alone[i]));
            t += b.alone.size() > 8 ? " and " + std::to_string(b.alone.size() - 8) + " more.\n" : ".\n";
        }
    }

    t += "\n## Critical path\n\n";
    if (!b.graph) {
        t += "Not known: Ninja did not say what each step waits for.\n";
    } else {
        t += "The longest chain of steps in the last build that each wait for the one before, and how long each waited for a free job.\n\n| Step | Kind | Takes | Waited |\n|---|---|--:|--:|\n";
        for (const BuildPath::Step& s : b.path.steps) {
            const NinjaStep& n = b.steps[s.step];
            t += "| " + cell(n.outs[0]) + " | " + std::string(ninja_step_kind(n.outs[0])) + " | " + ms_text(static_cast<double>(n.ms())) + " | " + (s.waited >= 10 ? ms_text(static_cast<double>(s.waited)) : "") + " |\n";
        }
    }

    t += "\n## Slowest files\n\n";
    {
        std::vector<const SlowUnit*> by;
        for (const SlowUnit& u : b.units) by.push_back(&u);
        std::ranges::stable_sort(by, [](const SlowUnit* x, const SlowUnit* y) { return x->seconds > y->seconds; });
        if (by.size() > 10) by.resize(10);
        const bool parts = !b.traces.empty();
        t += parts ? "| File | Takes | Reading it | Making code |\n|---|--:|--:|--:|\n" : "| File | Takes |\n|---|--:|\n";
        for (const SlowUnit* u : by) {
            t += "| " + cell(shown(b, u->source)) + " | " + secs(u->seconds) + " |";
            if (parts) {
                const auto it = b.traces.find(u->out);
                t += it == b.traces.end() ? "  |  |" : " " + secs(it->second.front) + " | " + secs(it->second.back) + " |";
            }
            t += "\n";
        }
    }

    t += "\n## Slower than before\n\n";
    if (b.growth.commits < 2) {
        t += "Nothing to compare with yet. Each build run from blit keeps how long every file took at its commit.\n";
    } else {
        if (b.growth.all > 1)
            t += "Every file takes " + times_text(b.growth.all) + " times as long since " + cell(b.growth.all_commit.substr(0, 10)) + " (" + ago(b.growth.all_at, now) +
                 "): a header they share, the compiler or its flags, or a busier machine.\n\n";
        if (b.growth.files.empty()) {
            t += "No file" + std::string(b.growth.all > 1 ? " stands out from the rest" : " takes longer than it did") + ", of the times kept at " + std::to_string(b.growth.commits) + " commits.\n";
        } else {
            t += "Of the times kept at " + std::to_string(b.growth.commits) + " commits, with the machine's faster and slower days taken out.\n\n| File | Before | Now | Since |\n|---|--:|--:|---|\n";
            for (size_t i = 0; i < b.growth.files.size() && i < 15; ++i) {
                const CompileGrowth::File& f = b.growth.files[i];
                t += "| " + cell(source_shown(b, f.out)) + " | " + ms_text(f.before) + " | " + ms_text(f.now) + " | " + cell(f.commit.substr(0, 10)) + ", " + ago(f.at, now) + " |\n";
            }
        }
    }

    const BuildSystem& sys = system_of(b);
    if (b.timed && !b.pch.empty()) {
        t += "\n## Precompiled headers\n\n";
        for (const PchAdvice& p : b.pch) {
            t += "**" + p.target + "** (" + count_text(p.units, "file", "files") + "): ";
            if (p.has) t += "has one already.\n\n";
            else if (!p.no.empty()) t += "not timed, " + p.no + ".\n\n";
            else if (!worth(p)) t += "one would save too little to be worth it (" + (p.saved > 0 ? secs(p.saved) : std::string("nothing")) + ").\n\n";
            else
                t += "would save " + saves(b, p.saved) + ". Each file reads these for " + secs(p.read) + "; precompiled, they are made once in " + secs(p.make) + " and loaded in " + secs(p.load) + ".\n\n" +
                     sys.pch(b, p) + "\n";
        }
        t += "\n## Unity builds\n\n";
        for (const UnityAdvice& u : b.unity) {
            t += "**" + u.target + "** (" + count_text(u.units, "file", "files") + "): ";
            if (u.has) t += "is one already.\n\n";
            else if (!u.no.empty()) t += "not timed, " + u.no + ".\n\n";
            else if (!worth(u)) t += "one would save too little to be worth it (" + (u.saved > 0 ? secs(u.saved) : std::string("nothing")) + ").\n\n";
            else
                t += "compiled " + (u.batches == 1 ? std::string("as one file") : std::to_string(u.batch) + " files at a time") + ", it would save " + saves(b, u.saved) + ": headers read once for all of " +
                     (u.batches == 1 ? "them" : "those") + ".\n\n" + sys.unity(b, u) + "\n";
        }
        t += "The two save the same reading of headers, so their savings do not add up. In a unity build a change to one file compiles its whole batch again, and two files of a batch cannot each have a `static` of the same name.\n";
    }
    return lined_up(t);
}

}  // namespace blit
