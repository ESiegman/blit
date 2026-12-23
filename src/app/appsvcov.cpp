// Coverage loaded into the editor: a report, or a simulator's database read
// by its vendor's own tool (covdb.hpp: vcover, urg, imc, nvc; the active
// configuration's `bin` is ahead of the PATH), or several runs' put
// together. The bins go in a tab (svcov.hpp) with the runs that reached
// each, and what each run brought; the lines that ran (covlines.hpp) go in
// the gutter, with the tests'. What could not be read is named, and the rest
// is shown. All of it is read on a worker, a step at a time.
#include <SDL3/SDL.h>

#include <unistd.h>

#include <algorithm>
#include <chrono>

#include "appsv.hpp"
#include "appsvtab.hpp"
#include "covdb.hpp"
#include "covlines.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hdlaccess.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "testaccess.hpp"
#include "tests.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 256u << 20;  // of one report read
constexpr int kToolMs = 15 * 60'000;   // a big database takes its tool minutes
constexpr size_t kMostTests = 200;     // of a merged database, each asked of its tool
constexpr size_t kMostFound = 8000;
constexpr size_t kRunsShown = 40;

const std::string kDot = " \xC2\xB7 ";

struct Found {
    i64 when = 0;
    std::string path;
};

// The reports and databases in a folder here, and as far as `depth` folders in.
void find_here(const std::string& dir, int depth, std::vector<Found>* out) {
    std::set<std::string> dbs;  // (a database of many files is one)
    for (const FsEntry& e : fs_list(dir)) {
        if (e.name.starts_with(".") || e.name == "node_modules" || out->size() >= kMostFound) continue;
        const std::string p = dir + "/" + e.name;
        std::string db;
        if (cov_db_of(p, e.dir, &db)) {
            SDL_PathInfo info;
            if (dbs.insert(db).second) out->push_back({SDL_GetPathInfo(db.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0, db});
        } else if (e.dir) {
            if (depth > 0) find_here(p, depth - 1, out);
        } else if (cov_report_name(e.name)) {
            SDL_PathInfo info;
            out->push_back({SDL_GetPathInfo(p.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0, p});
        }
    }
}

// The reports and databases in a folder, here or on another machine: the newest first.
std::vector<std::string> cov_files(const std::string& dir) {
    std::vector<std::string> out;
    if (!is_remote(dir)) {
        std::vector<Found> found;
        find_here(dir, 7, &found);
        std::ranges::stable_sort(found, std::greater<>(), &Found::when);
        for (Found& f : found) out.push_back(std::move(f.path));
        return out;
    }
    std::string text;
    if (!fs_run(dir,
                "find . -maxdepth 8 \\( -name '.?*' -o -name node_modules \\) -prune -o -type d -name '*.vdb' -prune -print -o -type f \\( -iname '*cov*' -o -name grpinfo.txt -o -name '*.ucdb' -o -name '*.ucd' -o -name "
                "'*.ncdb' \\) -print | head -n 2000 | tr '\\n' '\\0' | xargs -0 ls -1td",
                &text, 30'000))
        return out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string rel = text.substr(at, nl - at);
        at = nl + 1;
        if (!rel.starts_with("./")) continue;
        std::string db;
        const std::string p = dir + "/" + rel.substr(2);
        if (!cov_db_of(p, p.ends_with(".vdb"), &db)) db = cov_report_name(leaf(p)) ? p : std::string();
        if (!db.empty() && !std::ranges::contains(out, db)) out.push_back(db);
    }
    return out;
}

// What is still said of files of a kind: "3 bins".
std::string count_of(u64 n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

// The path as the programs on its machine know it.
std::string there_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

std::string host_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? host : std::string();
}

}  // namespace

// Coverage being read: what is to be, and what has been.
struct SvFeature::CovLoad {
    std::string title, root, bin, scratch;
    std::vector<CovRun> from;  // each file or database, and what its run is called
    size_t next = 0;
    FuncCov cov;
    CovLines lines;
    std::vector<std::pair<std::string, std::string>> unread;  // what, and why
    std::vector<std::string> notes;

    void read(const CovRun& src, std::stop_token stop);
    bool take_lines(const std::string& text, const std::string& dir);  // (false: it says nothing of lines)
    void read_db(const CovDbKind& k, const CovRun& src, std::stop_token stop);
};

bool SvFeature::CovLoad::take_lines(const std::string& text, const std::string& dir) {
    if (cov_lines_read(text, &lines)) return true;
    if (text.find("<coverage") == std::string::npos) return false;
    const std::vector<std::pair<std::string, FileCoverage>> files = parse_cobertura(text, dir);  // (nvc's)
    for (const auto& [file, c] : files) {
        for (const u32 l : c.missed) lines[file].try_emplace(l, false);
        for (const u32 l : c.hit) lines[file][l] = true;
    }
    return !files.empty();
}

void SvFeature::CovLoad::read(const CovRun& src, std::stop_token stop) {
    std::string db;
    if (const CovDbKind* k = cov_db_of(src.from, fs_kind(src.from) == 2, &db)) return read_db(*k, src, stop);
    std::string text, why;
    if (!fs_read(src.from, &text, kMostText)) return void(unread.push_back({leaf(src.from), "it cannot be opened"}));
    const bool some = take_lines(text, folder(src.from));
    FuncCov c;
    if (cov_read(text, &c, &why)) cov_merge(&cov, c, src);
    else if (!some) unread.push_back({leaf(src.from), why});
}

void SvFeature::CovLoad::read_db(const CovDbKind& k, const CovRun& src, std::stop_token stop) {
    const std::string name = leaf(src.from);
    // Its tool's reports go in a folder of blit's own, on the machine the
    // database is on, and are taken away once read.
    const std::string out = scratch, at = there_of(out);
    std::string said, log, text, why;
    const bool ran = fs_run(root, cov_db_script(k, there_of(src.from), at, bin), &said, kToolMs, stop);
    if (stop.stop_requested()) return;
    if (said.find(kCovNoTool) != std::string::npos) {
        return void(unread.push_back({name, not_installed(k.program, host_of(src.from)) + ".\nIt reads " + std::string(k.name) + "; without it, load a text or XML report made where it is"}));
    }
    (void)fs_read(out + "/log", &log);
    FuncCov c;
    const bool bins = fs_read(out + "/" + std::string(k.bins), &text, kMostText) && cov_read(text, &c, &why);
    std::string code;
    const bool some = fs_read(out + "/" + std::string(k.lines), &code, kMostText) && take_lines(code, there_of(root));
    if (!bins && !some) {
        std::string err = cov_db_error(log);
        if (err.empty()) err = !ran ? std::string(k.program) + " did not end" : why.empty() ? std::string("nothing in it") : why;
        unread.push_back({name, err});
    }
    if (bins) {
        // A merged database's tests: which bins each reached is asked of the tool.
        std::string listed;
        if (k.one_test && fs_read(out + "/" + std::string(k.tests), &listed)) {
            std::vector<std::string> tests = cov_db_tests(k, listed);
            const size_t all = tests.size();
            if (all > kMostTests) tests.clear();
            if (tests.size() > 1 && fs_run(root, cov_db_tests_script(k, there_of(src.from), tests, at, bin), &said, kToolMs, stop)) {
                for (size_t i = 0; i < tests.size() && !stop.stop_requested(); ++i) {
                    FuncCov one;
                    std::string t;
                    if (fs_read(cov_db_test_file(k, out, i), &t, kMostText) && cov_read(t, &one, &why)) cov_attribute(&c, one, {tests[i], src.from});
                }
                if (std::ranges::all_of(cov_parts(c), [](const CovPart& p) { return p.reached == 0; }) && c.covered()) {
                    c.runs.clear();
                    notes.push_back(name + " does not say which of its " + std::to_string(all) + " tests reached a bin" +
                                    (k.program == "vcover" ? ": vcover merge -testassociated keeps that" : std::string()));
                }
            } else if (all > kMostTests) {
                notes.push_back(name + " holds " + std::to_string(all) + " tests: too many to ask which reached each bin");
            }
        }
        cov_merge(&cov, c, src);
    }
    (void)fs_run(root, "rm -rf " + shq(at), &said);
}

void SvFeature::cov_pick() {
    const std::string* open = workspace_.open_folder();
    if (!open) return status_.notify("No project folder open", 1);
    auto ask = [this, root = *open](const std::vector<std::string>& found) {
        if (found.empty())
            return status_.notify("No coverage in the project: a simulator's database (.ucdb, .vdb, .ucd, .ncdb), or a file with \"cov\" in its name (Verilator's coverage.dat, a text or XML report)", 1);
        std::vector<std::string> rel, items;
        for (const std::string& f : found) rel.push_back(f.substr(root.size() + 1));
        const std::vector<CovChoice> choices = cov_choices(rel);
        for (const CovChoice& c : choices) items.push_back(c.label);
        status_.choose("Load functional coverage from", items, [this, root, choices, found, rel](int i) {
            if (i < 0 || static_cast<size_t>(i) >= choices.size()) return;
            const CovChoice& c = choices[static_cast<size_t>(i)];
            std::vector<std::string> paths;
            for (const size_t p : c.paths) paths.push_back(rel[p]);
            const std::vector<std::string> names = cov_run_names(paths);
            std::vector<CovRun> from;
            for (size_t k = 0; k < c.paths.size(); ++k) from.push_back({names[k], found[c.paths[k]]});
            cov_load(from.size() == 1 ? leaf(from[0].from) : c.label.substr(0, c.label.find(kDot)), root, std::move(from));
        });
    };
    if (!is_remote(*open)) return ask(cov_files(*open));
    tasks_.job([ask, root = *open](std::stop_token) -> std::function<void()> { return [ask, found = cov_files(root)] { ask(found); }; });
}

// A regression's jobs' coverage, each job's what is in its folder.
void SvFeature::cov_of_jobs(const RegressRun& run) {
    const std::string* open = workspace_.open_folder();
    if (!open) return;
    ui().cov_looking = true;
    tasks_.job([this, run, root = *open](std::stop_token stop) -> std::function<void()> {
        std::vector<CovRun> from;
        for (const RegressJob& j : run.jobs) {
            if (stop.stop_requested()) return [] {};
            const std::string dir = job_folder(j);
            const std::vector<std::string> found = fs_kind(dir) == 2 ? cov_files(dir) : std::vector<std::string>();
            const bool alone = std::ranges::count(run.jobs, true, [&](const RegressJob& o) { return o.test == j.test && o.seed == j.seed; }) == 1;
            const std::string name = alone ? j.test + (j.seed.empty() ? "" : " seed " + j.seed) : j.id;
            for (const std::string& f : found) from.push_back({found.size() == 1 ? name : name + " " + f.substr(dir.size() + 1), f});
        }
        return [this, root, from = std::move(from), title = run.name]() mutable {
            ui().cov_looking = false;
            if (from.empty()) return status_.notify("No coverage in this run's jobs' folders: each run has to save it there (see \"Functional coverage\" in docs/hdl.md for what run_options say so)", 1);
            cov_load(title, root, std::move(from));
        };
    });
}

void SvFeature::cov_load(const std::string& title, const std::string& root, std::vector<CovRun> from) {
    SvUi& u = ui();
    auto load = std::make_shared<CovLoad>();
    load->title = title, load->root = root, load->from = std::move(from);
    if (const SimConfigs* cs = configs(root, nullptr))
        if (const SimConfig* c = sim_config_find(*cs)) load->bin = c->bin;
    load->scratch = project_state(root, "coverage") + "/read-" + std::to_string(::getpid());
    u.cov_load = load;
    u.cov = u.cov_all = {}, u.cov_run = -1, u.cov_from = title, u.cov_said.clear(), u.cov_lines.clear();
    ++u.cov_gen;
    cov_fill(*show_tab("Coverage: " + title, kSvCov));
    cov_step();
}

void SvFeature::cov_step() {
    tasks_.job([this, load = ui().cov_load](std::stop_token stop) -> std::function<void()> {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);  // (then the tab says how far it is)
        while (load->next < load->from.size() && !stop.stop_requested()) {
            load->read(load->from[load->next++], stop);
            if (std::chrono::steady_clock::now() > until) break;
        }
        return [this, load] {
            SvUi& u = ui();
            if (u.cov_load != load) return;  // (another asked for since)
            const bool more = load->next < load->from.size();
            if (!more) cov_done();
            if (Doc* d = docs_.find_doc(u.tab_ids[kSvCov]); d && d->sv) cov_fill(*d);
            if (more) cov_step();
        };
    });
}

void SvFeature::cov_done() {
    SvUi& u = ui();
    const std::shared_ptr<CovLoad> load = std::exchange(u.cov_load, nullptr);
    u.cov_all = std::move(load->cov);
    u.cov = u.cov_all;
    ++u.cov_gen;
    for (std::string& s : load->notes) u.cov_said.push_back({std::move(s), false});
    // (what several have in common is said once)
    while (!load->unread.empty()) {
        const auto [name, why] = load->unread.front();
        const size_t more = std::erase_if(load->unread, [&](const auto& x) { return x.second == why; }) - 1;
        u.cov_said.push_back({name + (more ? " and " + count_of(more, "other") : std::string()) + ": " + why, true});
    }
    if (u.cov_all.groups.empty() && load->lines.empty() && !u.cov_said.empty()) {
        std::string said = u.cov_said.back().first;
        std::ranges::replace(said, '\n', ' ');
        status_.notify(said, 1);
    }

    // Each coverpoint's place: "NAME: coverpoint" / "NAME: cross" in a covergroup of the sources.
    u.cov_places.clear();
    std::vector<std::string> files;
    for (const SvFile& f : sources()) {
        files.push_back(f.path);
        std::string group;
        u32 ln = 0;
        for (size_t at = 0; at <= f.text.size();) {
            size_t nl = f.text.find('\n', at);
            if (nl == std::string::npos) nl = f.text.size();
            const std::string_view l = std::string_view(f.text).substr(at, nl - at);
            at = nl + 1;
            ++ln;
            if (const size_t k = l.find("covergroup "); k != std::string_view::npos && (k == 0 || l[k - 1] == ' ' || l[k - 1] == '\t')) {
                size_t s = k + 11;
                while (s < l.size() && l[s] == ' ') ++s;
                size_t e = s;
                while (e < l.size() && (std::isalnum(static_cast<unsigned char>(l[e])) || l[e] == '_')) ++e;
                group = std::string(l.substr(s, e - s));
                continue;
            }
            if (l.find("endgroup") != std::string_view::npos) group.clear();
            if (group.empty()) continue;
            for (const char* kw : {"coverpoint", "cross"}) {
                const size_t k = l.find(kw);
                if (k == std::string_view::npos) continue;
                const size_t colon = l.rfind(':', k);
                if (colon == std::string_view::npos) continue;
                size_t e = colon;
                while (e > 0 && l[e - 1] == ' ') --e;
                size_t s = e;
                while (s > 0 && (std::isalnum(static_cast<unsigned char>(l[s - 1])) || l[s - 1] == '_')) --s;
                if (s < e) u.cov_places[group][std::string(l.substr(s, e - s))] = {f.path, ln, static_cast<u32>(s + 1)};
                break;
            }
        }
    }
    // (VHDL's and the rest of the project's, for what a report names itself)
    if (!is_remote(load->root))
        for (std::string& f : files_under(load->root, {".v", ".vh", ".vhd", ".vhdl", ".sv", ".svh"}, 8, 8000))
            if (!std::ranges::contains(files, f)) files.push_back(std::move(f));
    std::map<std::string, std::string> local;
    auto here = [&](const std::string& path) -> const std::string& {
        const auto [it, fresh] = local.try_emplace(path);
        if (fresh) it->second = is_remote(load->root) && path.starts_with("/") ? remote_path(host_of(load->root), path) : cov_local_path(path, files);
        return it->second;
    };
    for (CovGroup& g : u.cov_all.groups)
        for (CovPoint& p : g.points)
            if (!p.file.empty()) p.file = here(p.file);
    u.cov = u.cov_all;

    // The lines that ran, in the gutter.
    std::map<std::string, std::map<u32, bool>> by_file;
    size_t elsewhere = 0, ran = 0, all = 0;
    for (const auto& [path, at] : load->lines) {
        const std::string& f = here(path);
        elsewhere += f.empty();
        for (const auto& [l, hit] : at)
            if (!f.empty()) by_file[f][l] |= hit;
    }
    if (load->lines.empty()) return;
    // (a simulator's own library among them is not the design's)
    if (!by_file.empty()) {
        for (const auto& [f, at] : by_file) all += at.size(), ran += static_cast<size_t>(std::ranges::count(at, true, &std::pair<const u32, bool>::second));
    } else {
        for (const auto& [path, at] : load->lines) all += at.size(), ran += static_cast<size_t>(std::ranges::count(at, true, &std::pair<const u32, bool>::second));
    }
    if (!all) return;
    std::vector<std::pair<std::string, FileCoverage>> shown;
    for (const auto& [f, at] : by_file) {
        FileCoverage c;
        for (const auto& [l, hit] : at) (hit ? c.hit : c.missed).push_back(l);
        c.percent = at.empty() ? 0 : 100.0 * static_cast<double>(c.hit.size()) / static_cast<double>(at.size());
        shown.push_back({f, std::move(c)});
    }
    const size_t files_shown = shown.empty() ? 0 : tests_.test_take_coverage(std::move(shown), load->root);
    char pct[32];
    std::snprintf(pct, sizeof pct, "%.1f%%", 100.0 * static_cast<double>(ran) / static_cast<double>(all));
    u.cov_lines = "Lines run " + std::string(pct) + kDot + std::to_string(ran) + " of " + std::to_string(all) + kDot +
                  (files_shown ? "in the gutter of " + count_of(files_shown, "file") : std::string("their files are not in the project")) +
                  (files_shown && elsewhere ? ", " + std::to_string(elsewhere) + " not in the project" : std::string());
}

void SvFeature::cov_fill(Doc& d) {
    SvUi& u = ui();
    SvOut o;
    char pct[32];
    if (const std::shared_ptr<CovLoad>& load = u.cov_load) {
        o.put("Reading " + load->title, kStAccent);
        if (load->next < load->from.size()) {
            const CovRun& now = load->from[load->next];
            std::string db;
            const CovDbKind* k = cov_db_of(now.from, now.from.ends_with(".vdb"), &db);
            o.put(kDot + (load->from.size() > 1 ? std::to_string(load->next + 1) + " of " + std::to_string(load->from.size()) + ", " : std::string()) + leaf(now.from) +
                      (k ? ", by " + std::string(k->program) : std::string()) + "\xE2\x80\xA6",
                  kStMuted);
        }
        o.end();
        return fill(d, o, 0);
    }
    const bool many = u.cov_all.runs.size() > 1;
    const u32 cov = u.cov.covered(), cnt = u.cov.counted();
    std::snprintf(pct, sizeof pct, "%.1f%%", cnt ? 100.0 * cov / cnt : 100.0);
    o.put(cnt ? "Functional coverage " + std::string(pct) : std::string("No covergroups"), kStAccent);
    o.put((cnt ? kDot + std::to_string(cov) + " of " + std::to_string(cnt) + " bins" : std::string()) + kDot + u.cov_from, kStMuted);
    if (u.cov_run >= 0) o.put(kDot + "only " + u.cov_all.runs[static_cast<size_t>(u.cov_run)].name, kStWarn);
    else if (many) o.put(kDot + std::to_string(u.cov_all.runs.size()) + " runs merged", kStMuted);
    o.end();
    o.put("Enter the coverpoint in the source" + kDot + "x a cross as a matrix" + (many ? kDot + "t the runs that reached it" : std::string()), kStMuted);
    o.end();
    if (!u.cov_lines.empty()) o.put(u.cov_lines), o.end();
    for (const auto& [said, bad] : u.cov_said) {
        const size_t nl = said.find('\n');  // (what to do about it, on a line of its own)
        o.put((bad ? "Not read: " : "") + said.substr(0, nl), bad ? kStError : kStWarn);
        o.end();
        if (nl != std::string::npos) o.put("  " + said.substr(nl + 1), kStMuted), o.end();
    }

    if (many) {
        o.end();
        o.put("Runs", kStAccent);
        o.end();
        const std::vector<CovPart> parts = cov_parts(u.cov_all);
        size_t wide = 0;
        for (size_t i = 0; i < std::min(parts.size(), kRunsShown); ++i) wide = std::max<size_t>(wide, width_of(u.cov_all.runs[i].name));
        for (size_t i = 0; i < std::min(parts.size(), kRunsShown); ++i) {
            const std::string& n = u.cov_all.runs[i].name;
            SvAct a;
            a.run = static_cast<i64>(i);
            o.put("  " + n + std::string(wide - width_of(n) + 2, ' '), u.cov_run == a.run ? kStWarn : kStPlain);
            o.put(count_of(parts[i].reached, "bin") + (parts[i].alone ? ", " : ""), kStMuted);
            if (parts[i].alone) o.put(std::to_string(parts[i].alone) + " by it alone", kStOk);
            o.end(a);
        }
        if (parts.size() > kRunsShown) o.put("  and " + std::to_string(parts.size() - kRunsShown) + " more: t lists them", kStMuted), o.end();
    }

    for (size_t gi = 0; gi < u.cov.groups.size(); ++gi) {
        const CovGroup& g = u.cov.groups[gi];
        o.end();
        std::snprintf(pct, sizeof pct, "%5.1f%%", g.percent());
        o.put(std::string(pct) + "  ", g.percent() >= 100 ? kStOk : kStWarn);
        o.put(g.name, kStAccent);
        o.put("  " + std::to_string(g.covered()) + "/" + std::to_string(g.counted()) + (g.repeats ? ", counted with its type" : ""), kStMuted);
        SvAct ga;
        ga.group = static_cast<i64>(gi);
        o.end(ga);
        for (size_t pi = 0; pi < g.points.size(); ++pi) {
            const CovPoint& p = g.points[pi];
            SvAct a;
            a.group = static_cast<i64>(gi), a.point = static_cast<i64>(pi);
            const HdlPlace at = cov_place(g, p);
            a.file = at.file, a.line = at.line;
            std::snprintf(pct, sizeof pct, "%5.1f%%", p.percent());
            o.put(std::string(pct) + "    ", p.percent() >= 100 ? kStOk : p.covered() == 0 ? kStError : kStWarn);
            o.put(pad(p.name + (p.cross ? " (cross)" : ""), 24));
            o.put(cov_note(p), kStMuted);
            o.end(a);
            u32 named = 0;
            for (size_t bi = 0; bi < p.bins.size(); ++bi) {
                const CovBin& b = p.bins[bi];
                const bool hit = b.reached();
                named += hit && !b.ignored;
                SvAct ba = a;
                ba.bin = static_cast<i64>(bi);
                o.put("              " + pad(b.name, 24), b.ignored ? kStMuted : hit ? kStPlain : kStError);
                o.put(std::to_string(b.hits) + (b.ignored ? "  (ignored)" : b.of > 1 ? "  (" + std::to_string(b.of) + " bins)" : ""), b.ignored ? kStMuted : hit ? kStOk : kStError);
                if (many && u.cov_run < 0 && !b.by.empty()) o.put("  " + cov_by(u.cov_all, b), kStMuted);
                o.end(ba);
            }
            if (const u32 n = p.unnamed()) o.put("              " + std::to_string(n) + " more never hit", kStError), o.end(a);
            if (p.covered() > named) o.put("              " + std::to_string(p.covered() - named) + " more hit, not named in the report", kStMuted), o.end(a);
        }
    }
    fill(d, o);
}

HdlPlace SvFeature::cov_place(const CovGroup& g, const CovPoint& p) {
    SvUi& u = ui();
    if (const auto places = u.cov_places.find(cov_short(g.type.empty() ? g.name : g.type)); places != u.cov_places.end())
        if (const auto it = places->second.find(p.name); it != places->second.end()) return it->second;
    if (!p.file.empty() && p.line) return {p.file, p.line, 1};
    return {};
}

// One of the runs alone (-1: all of them again).
void SvFeature::cov_only(i64 run) {
    SvUi& u = ui();
    u.cov_run = run;
    u.cov = run < 0 ? u.cov_all : cov_of_run(u.cov_all, static_cast<u32>(run));
    ++u.cov_gen;
    if (Doc* d = docs_.find_doc(u.tab_ids[kSvCov]); d && d->sv) cov_fill(*d);
}

bool SvFeature::cov_key(Doc& d, const SvAct* a, const SDL_KeyboardEvent& k) {
    SvUi& u = ui();
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
        if (!a) return true;
        if (a->run >= 0) return cov_only(u.cov_run == a->run ? -1 : a->run), true;
        return go_source(*a, folder(d.sv->path)), true;
    }
    if (k.key == SDLK_X && !shift) {
        if (a && a->group >= 0 && a->point >= 0) cov_cross(static_cast<size_t>(a->group), static_cast<size_t>(a->point));
        return true;
    }
    if (k.key != SDLK_T || shift) return false;
    if (u.cov_all.runs.size() < 2) return status_.notify("This coverage is of one run"), true;
    // The runs that reached the bin at the cursor (anywhere else, all of them).
    std::vector<std::string> items;
    std::vector<i64> runs;
    if (u.cov_run >= 0) items.push_back("All the runs"), runs.push_back(-1);
    std::string of = "Show one run alone";
    if (a && a->bin >= 0) {
        const CovBin& b = u.cov_all.groups[static_cast<size_t>(a->group)].points[static_cast<size_t>(a->point)].bins[static_cast<size_t>(a->bin)];
        if (b.by.empty()) return status_.notify(b.hits ? "The database does not say which run reached " + b.name : "No run reached " + b.name), true;
        of = "The runs that reached " + b.name;
        std::vector<std::pair<u32, u64>> by = b.by;
        std::ranges::stable_sort(by, std::greater<>(), &std::pair<u32, u64>::second);
        for (const auto& [r, n] : by) items.push_back(u.cov_all.runs[r].name + (n ? kDot + std::to_string(n) + (n == 1 ? " hit" : " hits") : std::string())), runs.push_back(r);
    } else {
        for (size_t i = 0; i < u.cov_all.runs.size(); ++i) items.push_back(u.cov_all.runs[i].name), runs.push_back(static_cast<i64>(i));
    }
    status_.choose(of, items, [this, runs](int i) {
        if (i >= 0 && static_cast<size_t>(i) < runs.size()) cov_only(runs[static_cast<size_t>(i)]);
    });
    return true;
}

}  // namespace blit
