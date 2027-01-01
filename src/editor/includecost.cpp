// What added #include lines cost (includecost.hpp).
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <queue>
#include <set>
#include <unordered_map>
#include <utility>

#include "amount.hpp"
#include "asm.hpp"
#include "includecost.hpp"
#include "mdtext.hpp"
#include "slowbuild.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostFiles = 60'000;

std::string whole(const std::string& path, const std::string& dir) {
    const std::filesystem::path p(path);
    return (p.is_absolute() ? p : std::filesystem::path(dir) / p).lexically_normal().string();
}

// Whether a command's program answers from what it compiled before: by its name, or as a link named as the compiler.
bool through_cache(std::string_view program) {
    static constexpr std::string_view kThem[] = {"ccache", "sccache", "buildcache"};
    return std::ranges::find(kThem, path_base(program)) != std::end(kThem) || program.find("/ccache/") != std::string_view::npos;
}

std::string folder_of(const std::string& path) { return path.substr(0, path.find_last_of('/')); }

// The files the units reach. A file is a number, the same in every unit; a
// name found in none of a unit's folders is one too, as "<name>": whoever
// names it reads it, and what it brings is not known.
class Graph {
public:
    Graph(const std::string& file, const std::string& saved, const std::string& text, const IncludeFiles& files)
        : files_(files), edited_(id_of(file)), now_(include_lines(saved)), then_(include_lines(text)) {}

    // Units that search the same folders share what was found in them.
    size_t folders(const std::vector<std::string>& dirs) {
        const auto [it, fresh] = by_dirs_.try_emplace(dirs, searches_.size());
        if (fresh) searches_.push_back({dirs, {}, {}, {}, {}});
        return it->second;
    }
    size_t id_of(const std::string& path) {
        const auto [it, fresh] = ids_.try_emplace(path, paths_.size());
        if (fresh) paths_.push_back(path);
        return it->second;
    }
    // What an #include in `from` names.
    size_t named(size_t folders, size_t from, const IncludeLine& inc) {
        if (!inc.angled)
            if (const std::string beside = whole(inc.name, folder_of(paths_[from])); there(beside)) return id_of(beside);
        Search& s = searches_[folders];
        if (const auto it = s.found.find(inc.name); it != s.found.end()) return it->second;
        std::string path = "<" + inc.name + ">";
        if (inc.name.starts_with('/') && there(whole(inc.name, "/"))) path = whole(inc.name, "/");
        else
            for (const std::string& d : s.dirs)
                if (const std::string p = whole(inc.name, d); there(p)) {
                    path = p;
                    break;
                }
        return s.found[inc.name] = id_of(path);
    }
    // Every file reached from `from`, they too, but for those `had`; the
    // edited file's lines as they are in the buffer (`then`), or saved.
    std::vector<size_t> reach(size_t folders, const std::vector<size_t>& from, bool then, const std::vector<size_t>* had = nullptr) {
        ++round_;
        mark_.resize(std::max(mark_.size(), paths_.size()));
        if (had)
            for (const size_t f : *had) mark_[f] = round_;
        std::vector<size_t> out;
        const auto take = [&](size_t f) {
            if (f >= mark_.size()) mark_.resize(paths_.size());
            if (std::exchange(mark_[f], round_) != round_) out.push_back(f);
        };
        for (const size_t f : from) take(f);
        for (size_t i = 0; i < out.size(); ++i) {
            if (files_.stop && files_.stop()) break;
            for (const size_t f : edges(folders, out[i], then)) take(f);
        }
        return out;
    }
    size_t edited() const { return edited_; }
    bool outside(size_t f) const { return paths_[f].starts_with('<'); }
    const std::string& path(size_t f) const { return paths_[f]; }
    bool partial() const { return partial_; }

private:
    struct Search {
        std::vector<std::string> dirs;
        std::unordered_map<std::string, size_t> found;           // a name, in those folders
        std::unordered_map<size_t, std::vector<size_t>> edges;  // a file's #includes
        std::vector<size_t> now, then;                           // the edited file's
        bool edited = false;
    };

    std::vector<size_t> resolved(size_t folders, size_t f, const std::vector<IncludeLine>& lines) {
        std::vector<size_t> to;
        for (const IncludeLine& l : lines) to.push_back(named(folders, f, l));
        return to;
    }
    const std::vector<size_t>& edges(size_t folders, size_t f, bool then) {
        Search& s = searches_[folders];
        if (f == edited_) {
            if (!std::exchange(s.edited, true)) s.now = resolved(folders, f, now_), s.then = resolved(folders, f, then_);
            return then ? s.then : s.now;
        }
        if (const auto it = s.edges.find(f); it != s.edges.end()) return it->second;
        return s.edges[f] = resolved(folders, f, lines(f));
    }
    const std::vector<IncludeLine>& lines(size_t f) {
        const auto [it, fresh] = lines_.try_emplace(f);
        if (!fresh || outside(f)) return it->second;
        std::string text;
        if (lines_.size() > kMostFiles) partial_ = true;
        else if (files_.read(paths_[f], &text)) it->second = include_lines(text);
        return it->second;
    }
    bool there(const std::string& path) {
        const auto [it, fresh] = there_.try_emplace(path, false);
        if (fresh) it->second = path == paths_[edited_] || files_.is_file(path);  // (the edited file may not be on disk yet)
        return it->second;
    }

    const IncludeFiles& files_;
    std::unordered_map<std::string, size_t> ids_;
    std::vector<std::string> paths_;
    std::unordered_map<std::string, bool> there_;
    std::unordered_map<size_t, std::vector<IncludeLine>> lines_;
    std::map<std::vector<std::string>, size_t> by_dirs_;
    std::vector<Search> searches_;
    std::vector<u64> mark_;  // the last walk that reached each file
    u64 round_ = 0;
    bool partial_ = false;
    size_t edited_;
    std::vector<IncludeLine> now_, then_;
};

}  // namespace

std::vector<IncludeUnit> include_units(std::string_view commands) {
    std::vector<IncludeUnit> units;
    std::set<std::string> made;
    for (const CompileCommand& c : compile_commands_read(commands)) {
        IncludeUnit u;
        u.source = whole(c.file, c.dir), u.dir = c.dir;
        std::string source, out;
        (void)compile_words(c.words, &source, &out);
        if (!out.empty()) u.out = whole(out, c.dir);
        if (!made.insert(u.out.empty() ? u.source : u.out).second) continue;  // (an entry written twice)
        u.dirs = include_dirs(c.words, c.dir);
        for (size_t i = 0; i < c.words.size(); ++i) {
            if (c.words[i] != "-include") continue;
            if (i + 2 < c.words.size() && c.words[i + 1] == "-Xclang") ++i;  // (CMake's, for a precompiled header)
            if (i + 1 < c.words.size()) u.forced.push_back(c.words[++i]);
        }
        u.cached = !c.words.empty() && through_cache(c.words[0]);
        units.push_back(std::move(u));
    }
    return units;
}

std::vector<IncludeLine> includes_added(std::string_view saved, std::string_view text) {
    std::map<std::pair<std::string, bool>, int> had;
    for (const IncludeLine& l : include_lines(saved)) ++had[{l.name, l.angled}];
    std::vector<IncludeLine> added;
    for (IncludeLine& l : include_lines(text))
        if (--had[{l.name, l.angled}] < 0) added.push_back(std::move(l));
    return added;
}

size_t IncludeCost::fresh() const {
    return static_cast<size_t>(std::ranges::count_if(units, [](const Unit& u) { return u.fresh > 0; }));
}

IncludeCost include_cost(const std::string& file, const std::string& saved, const std::string& text, const std::vector<IncludeUnit>& units, const IncludeFiles& files,
                         const std::map<std::string, double>& ms) {
    IncludeCost c;
    c.file = file, c.all = units.size();
    const std::vector<IncludeLine> added = includes_added(saved, text);
    for (const IncludeLine& l : added) {
        IncludeCost::Header h;
        h.name = l.name, h.angled = l.angled;
        c.added.push_back(std::move(h));
    }
    Graph g(file, saved, text, files);
    for (const IncludeUnit& u : units) {
        if (files.stop && files.stop()) break;
        const size_t folders = g.folders(u.dirs), source = g.id_of(u.source);
        std::vector<size_t> from;
        for (const std::string& f : u.forced) {
            // (Looked for in the folder the compiler runs in first, then as an #include "..." is.)
            const std::string here = whole(f, u.dir);
            from.push_back(files.is_file(here) ? g.id_of(here) : g.named(folders, source, {f, false, 0}));
        }
        from.push_back(source);
        const std::vector<size_t> now = g.reach(folders, from, false);
        const std::set<size_t> reads(now.begin(), now.end());
        const bool reader = reads.contains(g.edited());
        std::vector<size_t> then;
        if (reader) then = g.reach(folders, from, true);
        const std::set<size_t> would(then.begin(), then.end());
        for (size_t i = 0; i < added.size(); ++i) {
            IncludeCost::Header& h = c.added[i];
            const size_t f = g.named(folders, g.edited(), added[i]);
            if (h.path.empty() && !g.outside(f)) h.path = g.path(f);
            const bool had = reads.contains(f);
            h.before += had;
            h.after += reader ? would.contains(f) : had;
            if (!reader || had) continue;
            ++h.fresh;
            h.brings = std::max(h.brings, g.reach(folders, {f}, true, &now).size() - 1);
        }
        if (!reader) continue;
        IncludeCost::Unit r;
        r.source = u.source, r.out = u.out;
        r.fresh = static_cast<size_t>(std::ranges::count_if(then, [&](size_t f) { return !reads.contains(f); }));
        if (const auto it = ms.find(u.out); it != ms.end() && !u.out.empty()) r.ms = it->second;
        c.less += std::ranges::any_of(now, [&](size_t f) { return !would.contains(f); });
        c.cached = c.cached || u.cached;
        c.units.push_back(std::move(r));
    }
    c.partial = g.partial();
    std::ranges::stable_sort(c.units, [](const IncludeCost::Unit& a, const IncludeCost::Unit& b) { return a.ms != b.ms ? a.ms > b.ms : a.source < b.source; });
    return c;
}

IncludeWork include_work(const IncludeCost& c, bool only_fresh, size_t jobs) {
    IncludeWork w;
    std::vector<double> times;
    for (const IncludeCost::Unit& u : c.units) {
        if (only_fresh && !u.fresh) continue;
        ++w.units;
        if (u.ms < 0) continue;
        ++w.known;
        w.ms += u.ms;
        times.push_back(u.ms);
    }
    std::ranges::sort(times, std::greater<>());
    std::priority_queue<double, std::vector<double>, std::greater<>> free;  // when each job is free
    for (size_t i = 0; i < std::max<size_t>(jobs, 1); ++i) free.push(0);
    for (const double t : times) {
        const double end = free.top() + t;
        free.pop();
        free.push(end);
        w.clock = std::max(w.clock, end);
    }
    return w;
}

std::string include_cost_markdown(const IncludeCost& c, const std::string& root, size_t jobs, bool database) {
    const auto shown = [&](const std::string& p) { return md_code_cell(!root.empty() && p.starts_with(root + "/") ? p.substr(root.size() + 1) : p); };
    const auto units = [](size_t n) { return std::to_string(n) + (n == 1 ? " translation unit" : " translation units"); };
    const auto written = [](const IncludeCost::Header& h) { return h.angled ? "<" + h.name + ">" : "\"" + h.name + "\""; };
    const size_t fresh = c.fresh();
    const IncludeWork some = include_work(c, true, jobs), all = include_work(c, false, jobs);

    std::string t = "# What the new #includes cost\n\n" + shown(c.file) + " as it is now, with ";
    for (size_t i = 0; i < c.added.size(); ++i) t += (!i ? "" : i + 1 == c.added.size() ? " and " : ", ") + md_code_cell("#include " + written(c.added[i]));
    t += " added, against the file as it was saved.\n\n";
    if (c.units.empty()) {
        t += "**Adds no work:** none of the " + units(c.all) + " reads this file.\n";
    } else if (!fresh) {
        t += "**Adds no work:** " + std::string(c.units.size() == 1 ? "the translation unit that reads this file reads" : "the " + units(c.units.size()) + " that read this file read") + " all of it already.\n";
    } else {
        t += "**" + units(fresh) + (fresh == 1 ? " gets" : " get") + " more to read**, of the " + std::to_string(c.units.size()) + " that read this file. ";
        if (!some.known) t += "No build has kept how long " + std::string(fresh == 1 ? "it takes" : "they take") + ", so there is no time to give.\n";
        else
            t += "Compiling " + std::string(fresh == 1 ? "it" : "them") + " again is about " + time_text(some.ms * 1e6) + " of work" +
                 (some.known < some.units ? ", counting only the " + std::to_string(some.known) + " with a time kept" : "") + ".\n";
    }
    if (c.less) t += "\nThe #includes taken out leave " + units(c.less) + " with less to read.\n";

    if (!c.units.empty()) {
        const auto row = [&](const std::string& what, const IncludeWork& w) {
            std::string work = "none", clock = "none";
            if (w.units && !w.known) work = clock = "no time kept";
            else if (w.units) {
                work = time_text(w.ms * 1e6), clock = time_text(w.clock * 1e6);
                if (w.known < w.units) work += " for " + std::to_string(w.known), clock += " for " + std::to_string(w.known);
            }
            return "| " + what + " | " + std::to_string(w.units) + " | " + work + " | " + clock + " |\n";
        };
        t += "\n## Compiled again\n\nSaving the file compiles all that read it, as any edit to it does.\n\n| | Units | One at a time | " + std::to_string(jobs) + " at once |\n|---|--:|--:|--:|\n";
        t += row("With more to read", some);
        t += row("All that read it", all);
    }

    t += "\n## The headers added\n\n| Header | New to | Brings | Recompiles |\n|---|--:|--:|--:|\n";
    for (const IncludeCost::Header& h : c.added) {
        t += "| " + (h.path.empty() ? md_code_cell(written(h)) : shown(h.path)) + " | " + std::to_string(h.fresh) + " | " +
             (!h.fresh ? "nothing" : h.path.empty() ? "not known" : std::to_string(h.brings) + (h.brings == 1 ? " file" : " files")) + " | " +
             (h.before == h.after ? std::to_string(h.after) : std::to_string(h.before) + " \xE2\x86\x92 " + std::to_string(h.after)) + " |\n";
    }

    t += "\nRecompiles: the translation units a later change to the header compiles.\n";

    if (fresh) {
        constexpr size_t kMost = 20;
        t += "\n## Translation units with more to read\n\n| File | New files | Took |\n|---|--:|--:|\n";
        size_t n = 0;
        for (const IncludeCost::Unit& u : c.units)
            if (u.fresh && ++n <= kMost) t += "| " + shown(u.source) + " | " + std::to_string(u.fresh) + " | " + (u.ms < 0 ? "no time kept" : time_text(u.ms * 1e6)) + " |\n";
        if (n > kMost) t += "\nAnd " + std::to_string(n - kMost) + " more.\n";
    }

    t += "\n## What this assumes\n\n";
    if (all.known) {
        t += "- **Times** are what the files took in earlier builds, without the new headers: reading those comes on top, and is not known before a build.\n";
        t += std::string("- **Compiler cache:** ") + (c.cached ? "the build has one, which has nothing for a text that changed, so each file counts in full. A time kept from a build it answered is too short.\n"
                                                                : "the compile commands name none, and each file counts in full.\n");
        t += "- **At once:** " + std::to_string(jobs) + (jobs == 1 ? " compile" : " compiles") + ", one for each of this machine's processors, and nothing else running.\n";
        t += "- Only compiling counts: no linking, and nothing of how long a whole build takes.\n";
    }
    t += "- The #include lines are read as text: one inside an `#if` counts whichever way it goes.\n";
    if (std::ranges::any_of(c.added, [](const IncludeCost::Header& h) { return h.path.empty(); }))
        t += "- A header in none of the include folders is the compiler's own, or not there yet: it is new to each file that no #include line brings it to by name.\n";
    if (!database) t += "- There is no compile_commands.json: every source in the folder counts as one translation unit, its headers looked for beside it, in the folder, `include` and `src`.\n";
    if (c.partial) t += "- **Incomplete:** the project has more files than are read for this, so the counts are too low.\n";
    return page_lined_up(t);
}

}  // namespace blit
