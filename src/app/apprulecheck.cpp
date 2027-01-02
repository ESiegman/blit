// "Check the code against its rules" and "Check the code against CERT C and
// C++" (rulecheck.hpp, certrules.hpp): the checkers that are installed run
// one after another in a terminal tab, over the project's folder, vendor
// folders and builds left out; once they end, each finding is a problem
// under its rule, and a page lists them by rule. What the project waives
// (accepted.hpp) is left out of Problems and counted on the page.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <thread>

#include <unistd.h>

#include "accepted.hpp"
#include "acceptedmarks.hpp"
#include "appaccepted.hpp"
#include "apprulecheck.hpp"
#include "asm.hpp"
#include "certrules.hpp"
#include "cmakeproj.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "misra.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "rulecheck.hpp"
#include "rulewaive.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "syntax.hpp"
#include "trust.hpp"

namespace blit {

namespace {

std::string name_of(const std::string& path) { return std::string(path_base(path)); }

std::string relative(const std::string& root, const std::string& path) { return path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; }

// ("~/x" for one of the user's own.)
std::string shown(const std::string& root, const std::string& path) {
    return short_path(path, &root);
}

bool c_file(std::string_view p) {
    return std::ranges::any_of(std::initializer_list<std::string_view>{".c", ".cc", ".cpp", ".cxx", ".c++", ".C", ".cppm"}, [&](std::string_view e) { return p.ends_with(e); });
}

// The program of a tool's that is on the PATH.
bool program_of(const RuleTool& t, RuleRun* in) {
    for (const char* p : t.programs)
        if (in->program = Engine::which("", p); !in->program.empty()) return in->program_name = p, true;
    return false;
}

}  // namespace

// The last run of one of the two, kept so that a waiver is applied at once.
struct RuleCheckFeature::Check {
    std::string title;                // the set of its problems
    bool cert = false;
    std::string root;
    std::vector<RuleHit> hits;        // every one, the waived too
    std::vector<size_t> told;         // those in Problems, by their place in `hits`
    std::vector<BuildProblem> said;   // and as they are there
    std::set<std::string> rules;      // the rules it looked for
    bool whole = false;               // (the project, not one file)
    u64 problems = 0;
    bool running = false;
    u64 asked = 0;                    // its runs so far: only the newest one's findings are told
};

struct RuleCheckFeature::Ask {
    Check* check = nullptr;
    u64 n = 0;                       // which of its runs
    RuleRun in;                      // what every tool is told
    std::vector<std::pair<const RuleTool*, RuleRun>> runs;
    std::map<std::string, std::string> about;
    std::set<std::string> rules;     // the rules looked for
    std::vector<std::string> missing;
    std::string absent;              // the first tool that isn't there
    bool c = false, cpp = false;     // the languages checked
    std::string why;                 // it can't be run: what is said
};

RuleCheckFeature::RuleCheckFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, SessionAccess& session)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), session_(session), rules_(std::make_unique<Check>()), cert_(std::make_unique<Check>()) {
    rules_->title = "Rules";
    cert_->title = "CERT C and C++";
    cert_->cert = true;
}
RuleCheckFeature::~RuleCheckFeature() = default;

bool RuleCheckFeature::busy() const { return rules_->running || cert_->running; }

std::string RuleCheckFeature::project(const char* what) {
    const std::string root = workspace_.work_root();
    if (root.empty()) status_.notify("Open a project's folder to check it against " + std::string(what), 1);
    else if (is_remote(root)) status_.notify("The rules are checked in a project on this machine", 1);
    else return root;
    return {};
}

namespace {

// What both checks are told of the project.
RuleRun run_of(const std::string& root, const char* kind) {
    static unsigned n = 0;
    RuleRun in;
    in.root = root;
    in.dir = cache_dir() + "/rulecheck/" + kind + "-" + std::to_string(::getpid()) + "-" + std::to_string(++n);
    std::vector<std::string> names;
    for (const FsEntry& e : fs_list(root))
        if (e.dir) names.push_back(e.name);
    in.skip = misra_vendor_dirs(names, [](const std::string& f, const void* r) { return fs_kind(*static_cast<const std::string*>(r) + "/" + f) == 2; }, &root);
    in.jobs = static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1u, 16u));
    return in;
}

}  // namespace

// ---------------------------------------------------------------- the project's rules

// The rule files there are: the project's where semgrep's and ast-grep's
// users keep them and in .blit/rules, the user's own beside init.lua, and
// those of the folders check.rules names. Each engine is given copies of its
// own, in one folder: neither reads a folder that has the other's.
void RuleCheckFeature::check_rules(bool whole) {
    const std::string root = project("its rules");
    if (root.empty()) return;
    std::string only;
    if (!whole) {
        if (const std::string path = docs_.front_path(); !path.empty() && !is_remote(path)) only = full_path(path);
        if (only.empty() || fs_kind(only) != 1) return status_.notify("The project's rules: a file of this machine in front", 1);
    }
    std::vector<std::string> places;
    for (const char* p : {"/.semgrep.yml", "/.semgrep.yaml", "/semgrep.yml", "/semgrep.yaml", "/.semgrep", "/.blit/rules"}) places.push_back(root + p);
    places.push_back(parent_of(default_init_path()) + "/rules");
    std::vector<std::string> wrong;  // (settings that name nothing here)
    for (const std::string& s : workspace_.config().check_rules) {
        std::string p = from_tilde(s);
        if (!p.starts_with('/')) p = root + "/" + p;
        if (fs_kind(p)) places.push_back(std::move(p));
        else wrong.push_back(s);
    }
    auto ask = std::make_shared<Ask>();
    ask->check = rules_.get(), ask->n = ++rules_->asked;
    ask->in = run_of(root, "rules");
    ask->in.only = only;
    for (const std::string& s : wrong)
        ask->missing.push_back("`" + s + "`, which check.rules names, is not on this machine. blit fetches no rules: download them, and name their folder.");
    rules_->running = true;
    tasks_.job([this, ask, root, places](std::stop_token) -> std::function<void()> {
        struct Pile {
            size_t files = 0;
            std::set<std::string> ids;
            std::string dir, config;
        };
        std::map<const RuleTool*, Pile> piles;
        std::set<std::string> seen;
        size_t n = 0;
        std::string err;
        auto take = [&](const std::string& path, bool copy) {
            std::string text;
            std::vector<std::string> ids;
            if (name_of(path).find(".test.") != std::string::npos || !seen.insert(path).second || !fs_read(path, &text, 4u << 20)) return;
            const RuleTool* t = rule_file_tool(text, &ids);
            if (!t) return;
            Pile& p = piles[t];
            for (std::string& id : ids) {
                ask->about.emplace(id, shown(root, path));
                p.ids.insert(std::move(id));
            }
            if (!copy) return;
            if (p.dir.empty()) p.dir = ask->in.dir + "/" + t->name;
            if (fs_mkdirs(p.dir + "/rules", &err) && fs_write(p.dir + "/rules/" + std::to_string(++n) + "-" + name_of(path), text, &err)) ++p.files;
        };
        for (const std::string& p : places) {
            if (fs_kind(p) == 1) take(p, true);
            else for (const std::string& f : files_under(p, {".yml", ".yaml"}, 12, 20000)) take(f, true);
        }
        // ast-grep's own project file names folders of rules, which it finds itself.
        for (const char* name : {"/sgconfig.yml", "/sgconfig.yaml"}) {
            std::string text;
            if (!fs_read(root + name, &text)) continue;
            Pile& p = piles[&rule_tools()[1]];
            p.config = root + name;
            for (const std::string& d : sgconfig_dirs(text))
                for (const std::string& f : files_under(d.starts_with("/") ? d : root + "/" + d, {".yml", ".yaml"}, 12, 20000)) take(f, false);
            break;
        }
        for (auto& [t, p] : piles) {
            RuleRun in = ask->in;
            if (!program_of(*t, &in)) {
                if (ask->absent.empty()) ask->absent = t->programs[0];
                ask->missing.push_back(std::string(t->name) + " is not installed, so its " + std::to_string(p.ids.size()) + (p.ids.size() == 1 ? " rule was" : " rules were") + " not checked.");
                continue;
            }
            if (p.files) in.rules = p.dir + "/rules";
            in.config = p.config;
            if (p.files && t == &rule_tools()[1]) {
                in.rules = p.dir;
                if (!fs_write(p.dir + "/sgconfig.yml", "ruleDirs: [rules]\n", &err)) ask->why = "Cannot write in " + p.dir + ": " + err;
            }
            ask->rules.insert(p.ids.begin(), p.ids.end());
            ask->runs.emplace_back(t, std::move(in));
        }
        if (piles.empty())
            ask->why = "No rules to check: put semgrep's or ast-grep's in .semgrep/ or .blit/rules/ in the project, or name a folder of shared ones in check.rules (Settings)";
        return [this, ask] { run(ask); };
    });
}

// ---------------------------------------------------------------- CERT

void RuleCheckFeature::check_cert(bool whole) {
    const std::string root = project("CERT C and C++");
    if (root.empty()) return;
    auto ask = std::make_shared<Ask>();
    ask->check = cert_.get(), ask->n = ++cert_->asked;
    ask->in = run_of(root, "cert");
    if (!whole) {
        const std::string path = docs_.front_path();
        if (path.empty() || is_remote(path) || (!c_file(path) && !path.ends_with(".h") && !path.ends_with(".hpp") && !path.ends_with(".hh") && !path.ends_with(".hxx")))
            return status_.notify("CERT C and C++: a C or C++ file of this machine in front", 1);
        ask->in.only = path;
    }
    ask->in.db_dir = cmake_compile_db_dir(root, nullptr);
    cert_->running = true;
    tasks_.job([this, ask, root](std::stop_token) -> std::function<void()> {
        RuleRun& in = ask->in;
        for (const std::string& at : {root + "/build", root})
            if (in.db_dir.empty() && fs_kind(at + "/compile_commands.json") == 1) in.db_dir = at;
        for (const char* n : {"cppcheck-suppressions.txt", ".cppcheck-suppressions"})
            if (in.suppressions.empty() && fs_kind(root + "/" + n) == 1) in.suppressions = root + "/" + n;
        std::vector<CompileCommand> all;
        std::string db;
        if (!in.db_dir.empty() && fs_read(in.db_dir + "/compile_commands.json", &db, 512u << 20)) all = compile_commands_read(db);
        else for (std::string& f : files_under(root, {".c", ".cc", ".cpp", ".cxx", ".c++", ".C", ".cppm"}, 24, 50000)) all.push_back({std::move(f), {}, {}});
        std::set<std::string> had;
        bool any_c = false, any_cpp = false;
        for (const auto& [f, dir, words] : all) {
            const bool ours = f.starts_with(root + "/") && std::ranges::none_of(in.skip, [&](const std::string& s) { return f.starts_with(root + "/" + s + "/"); });
            if (!ours || !c_file(f) || f.find('\n') != std::string::npos || fs_kind(f) != 1 || !had.insert(f).second) continue;
            (cert_cpp_file(f, false) ? any_cpp : any_c) = true;
            in.files.push_back(f);
            in.dirs.push_back(dir);
        }
        in.cpp = any_cpp;
        if (!in.only.empty()) {
            const auto i = std::ranges::find(in.files, in.only);
            in.dirs = {i == in.files.end() ? std::string() : in.dirs[static_cast<size_t>(i - in.files.begin())]};
            in.files = {in.only};
            any_cpp = cert_cpp_file(in.only, in.cpp), any_c = !any_cpp;
        }
        ask->c = any_c, ask->cpp = any_cpp;
        if (in.files.empty()) ask->why = "No C or C++ sources of the project's own to check";
        std::string first;
        for (const RuleTool& t : cert_tools()) {
            RuleRun one = in;
            if (first.empty()) first = t.programs[0];
            if (program_of(t, &one)) ask->runs.emplace_back(&t, std::move(one));
            else ask->missing.push_back(std::string(t.name) + " is not installed, so what it alone finds was not looked for.");
        }
        if (ask->runs.empty()) ask->absent = first;
        for (const CertRule& r : cert_rules()) ask->about[r.id] = r.asks;
        return [this, ask] { run(ask); };
    });
}

// ---------------------------------------------------------------- the run

void RuleCheckFeature::run(std::shared_ptr<Ask> ask) {
    Check& c = *ask->check;
    if (ask->n != c.asked) return;
    auto off = [&](const std::string& why) {
        c.running = false;
        std::error_code ec;
        std::filesystem::remove_all(ask->in.dir, ec);
        if (!why.empty()) status_.notify(why, 1);
    };
    if (!ask->why.empty()) return off(ask->why);
    if (ask->runs.empty()) {
        off({});
        const std::string what = c.cert ? std::string("CERT C and C++ are checked by clang-tidy and cppcheck, and neither is installed")
                                        : "The rules are written for " + ask->absent + ", which is not installed";
        return status_.notify_act(what, 1, "Install", [this, p = ask->absent] { status_.install_offer(p, ""); });
    }
    // (ast-grep loads what customLanguages names: a library is code of the folder's.)
    for (const auto& [t, in] : ask->runs) {
        std::string text;
        if (in.config.empty() || folder_trusted(in.root) || !fs_read(in.config, &text) || !sgconfig_loads_code(text)) continue;
        if (!status_.confirm("Trust " + in.root + "?\n\n" + name_of(in.config) + " has ast-grep load libraries of this folder's (customLanguages), which run as programs do, and you have not trusted the folder yet."
                             "\n\n" + session_.trust_lets(in.root), "Trust and run", "Cancel", false))
            return off("The rules were not checked: the folder is not trusted");
        session_.trust_folder(in.root);
    }
    std::vector<std::string> parts;
    for (const auto& [t, in] : ask->runs) parts.push_back(t->script(in));
    std::string err;
    const std::string sh = ask->in.dir + "/run.sh";
    if (!fs_mkdirs(ask->in.dir, &err) || !fs_write(sh, rule_script(ask->in, parts), &err)) return off("Cannot write in " + ask->in.dir + ": " + err);
    // (Its last findings go as a build's do when it starts again: left there,
    // their errors would have this run shown as one that failed.)
    c.hits.clear(), c.told.clear(), c.said.clear(), c.rules.clear();
    if (c.problems) build_.forget_problems(c.problems);
    tasks_.run_command(ask->in.root, "sh " + sh_word(sh), c.title, [this, ask](int) { read(ask); });
}

void RuleCheckFeature::read(std::shared_ptr<Ask> ask) {
    tasks_.job([this, ask](std::stop_token stop) -> std::function<void()> {
        auto r = std::make_shared<RuleReport>();
        const std::string dir = ask->in.dir;
        const bool done = fs_kind(dir + "/done") == 1;
        const RuleOutput out = [dir](const std::string& name) {
            std::string text;
            fs_read(dir + "/" + name, &text, 512u << 20);
            return text;
        };
        if (done)
            for (const auto& [t, in] : ask->runs) {
                t->read(in, out, r.get());
                if (!ask->check->cert) continue;
                for (std::string& id : cert_looked_for(*t, t == cert_tools().data() ? out("tidy.checks") : std::string(), ask->c, ask->cpp)) ask->rules.insert(std::move(id));
            }
        rule_hits_sort(r.get());
        // (cppcheck names a suppression that matched nothing; where it is written is read in the sources.)
        auto marks = std::make_shared<std::vector<Accepted>>();
        bool all = true;
        const bool unused = std::ranges::any_of(r->unused, [](const CppcheckUnused& u) { return !u.id.starts_with("misra-"); });
        if (unused) *marks = accepted_marks_under(ask->in.root, stop, &all);
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        return [this, ask, r, done, unused, marks] {
            Check& c = *ask->check;
            if (ask->n != c.asked) return;
            c.running = false;
            if (!done) return status_.notify(c.title + ": stopped before its end, so nothing is said of it", 1);
            c.root = ask->in.root;
            c.whole = ask->in.only.empty();
            c.hits = std::move(r->hits);
            c.rules = std::move(ask->rules);
            if (c.cert && c.whole) {
                if (unused) accepted_looks().every_mark(c.root, std::move(*marks));
                accepted_looks().put("cppcheck", cppcheck_look(c.root, std::move(r->unused), false));
            }
            tell(c);
            accepted_tell(panels_);
            // The page: by rule, with what was waived and what was not looked at.
            RulePage p;
            p.title = (c.cert ? c.title : std::string("The project's rules")) + (c.whole ? "" : ": " + name_of(ask->in.only));
            p.root = c.root;
            for (const auto& [t, in] : ask->runs) p.ran.push_back(in.program_name);
            p.missing = ask->missing, p.troubles = r->troubles, p.about = ask->about;
            if (c.whole) p.skip = ask->in.skip;
            p.about_heading = c.cert ? "What it asks" : "From";
            std::set<size_t> told(c.told.begin(), c.told.end());
            const AcceptedStore accepted = accepted_load(c.root);
            std::map<const Accepted*, u64> counts;
            for (size_t i = 0; i < c.hits.size(); ++i) {
                if (told.contains(i)) p.hits.push_back(c.hits[i]);
                else if (const Accepted* a = accepted.find(finding(c, c.hits[i]))) ++counts[a];
            }
            for (const Accepted& a : accepted.list)
                if (const auto n = counts.find(&a); n != counts.end()) p.waived.push_back({a.what, a.where, a.reason, n->second});
            if (c.cert && c.whole) p.after = cert_coverage({c.rules.begin(), c.rules.end()}, c.hits, ask->c, ask->cpp);
            const size_t n = p.hits.size(), waived = c.hits.size() - n;
            const bool trouble = !p.troubles.empty() || !p.missing.empty();
            panels_.open_page(p.title, rule_page(p));
            status_.notify(c.title + ": " + (n == 0 ? "nothing found" : std::to_string(n) + (n == 1 ? " finding" : " findings") + ", in Problems") + (waived ? " (" + std::to_string(waived) + " waived)" : "") +
                               (trouble ? "; not everything could be checked, as the page says" : ""),
                           n || trouble ? 1 : 0);
        };
    });
}

// ---------------------------------------------------------------- the findings, and those waived

void RuleCheckFeature::tell(Check& c) {
    const AcceptedStore accepted = accepted_load(c.root);
    std::vector<RuleHit> left;
    c.told.clear();
    for (size_t i = 0; i < c.hits.size(); ++i) {
        if (accepted.find(finding(c, c.hits[i]))) continue;
        c.told.push_back(i);
        left.push_back(c.hits[i]);
    }
    c.said = rule_problems(left, c.cert);
    if (c.problems) build_.forget_problems(c.problems);  // (its last ones, which these replace)
    panels_.problems(&c.problems, c.title, c.said);
    // What it says of an entry: how many of its findings that one is for,
    // and none only where the whole project was looked through for its rule.
    AcceptedLook look;
    look.root = c.root;
    look.use = [&c](const Accepted& a) -> AcceptedUse {
        if (a.kind != Accepted::kRule) return {};
        const i64 n = std::ranges::count_if(c.hits, [&](const RuleHit& h) { return accepted_matches(a, finding(c, h)); });
        if (!n && !(c.whole && c.rules.contains(a.what))) return {};
        return {n, n ? "" : a.what + " finds nothing there now"};
    };
    look.again = [this, &c] {
        if (!c.running) tell(c);
    };
    accepted_looks().put(c.title, std::move(look));
}

// A finding as an entry is held against it: its path from the project's folder.
AcceptedFinding RuleCheckFeature::finding(const Check& c, const RuleHit& h) { return {Accepted::kRule, h.rule, relative(c.root, h.path), {}, h.line}; }

// "Waive the rule's finding…": the one picked in Problems while its keys are
// there, else the cursor's line's.
void RuleCheckFeature::waive() {
    const std::vector<BuildProblem>& all = build_.build_problems();
    struct Ours {
        Check* check = nullptr;
        size_t at = 0;  // in its hits
        RuleHit hit;
    };
    auto ours = [&](const BuildProblem& p, Ours* o) {
        for (Check* c : {rules_.get(), cert_.get()})
            for (size_t i = 0; i < c->said.size(); ++i) {
                const BuildProblem& q = c->said[i];
                if (p.code != q.code || p.path != q.path || p.line != q.line || p.col != q.col || p.message != q.message) continue;
                *o = {c, c->told[i], c->hits[c->told[i]]};
                return true;
            }
        if (!p.code.starts_with("misra-")) return false;  // (cppcheck's MISRA check, whose findings are its run's own)
        RuleHit h;
        h.rule = p.code, h.path = p.path, h.line = p.line;
        h.by.push_back({&cert_tools()[1], p.code, 0, {}});
        *o = {nullptr, 0, std::move(h)};
        return true;
    };
    auto o = std::make_shared<Ours>();
    const size_t picked = panels_.panel_problem();
    const bool there = picked < all.size() && ours(all[picked], o.get());
    if (!(there && panels_.panel_has_keyboard()) && docs_.front_doc()) {
        const std::string path = full_path(docs_.front_doc()->ed.path);
        const u32 line = static_cast<u32>(docs_.front_cursor_line()) + 1;
        const bool picked_here = there && all[picked].path == path && all[picked].line == line;
        if (!picked_here) *o = {};
        for (size_t i = 0; i < all.size() && !picked_here; ++i)
            if (all[i].path == path && all[i].line == line && ours(all[i], o.get())) break;
    }
    if (o->hit.rule.empty()) return status_.notify("No finding of a rule check here: pick one in Problems, or put the cursor on its line", 1);
    if (is_remote(o->hit.path)) return status_.notify("Waivers are written in this machine's files", 1);
    std::vector<std::string> ways = {"On this line: a comment before it in the source"};
    if (o->check) ways.push_back("In the whole file: an entry of the accepted findings");
    status_.choose("Waive " + o->hit.rule + " at " + name_of(o->hit.path) + ":" + std::to_string(o->hit.line), ways, [this, o](int way) {
        if (way != 0 && way != 1) return;
        accepted_ask(status_, "Why is it accepted?", [this, o, way](const std::string& reason, const std::string& until) {
            const RuleHit& h = o->hit;
            if (way == 1) {
                Accepted a;
                a.what = h.rule, a.where = accepted_path(relative(o->check->root, h.path)), a.reason = reason, a.until = until;
                const auto now = std::ranges::count_if(o->check->hits, [&](const RuleHit& x) { return accepted_matches(a, finding(*o->check, x)); });
                return accepted_keep(status_, o->check->root, a, static_cast<u64>(now), [this, o, a](const std::string& file) {
                    session_.reload_changed();
                    tell(*o->check);
                    accepted_tell(panels_);
                    status_.notify("Waived: " + a.what + " in " + a.where + " (" + file + ")");
                });
            }
            if (!docs_.open_file(h.path.c_str()) || !docs_.front_doc() || docs_.vendor_refuse(*docs_.front_doc())) return;
            Editor& ed = docs_.front_doc()->ed;
            if (h.line == 0 || h.line > ed.buf.line_count()) return;
            const std::string text = ed.buf.text(0, ed.buf.size());
            std::string why;
            const std::string comment = rule_waive_comment(text, h, docs_.front_language(), reason, &why, until);
            if (comment.empty()) return status_.notify("Not waived in the source: " + why, 1);
            const u64 at = ed.buf.line_start(h.line - 1);
            ed.replace(at, at, comment);
            if (Check* c = o->check) {  // (gone from the list, and those after it where they are now)
                const u32 lines = static_cast<u32>(std::ranges::count(comment, '\n'));
                std::erase_if(c->hits, [&](const RuleHit& x) { return x.rule == h.rule && x.path == h.path && x.line == h.line && x.col == h.col; });
                for (RuleHit& x : c->hits)
                    if (x.path == h.path && x.line >= h.line) x.line += lines;
                tell(*c);
            }
            status_.notify("Waived: " + h.rule + " at line " + std::to_string(h.line) + " (save the file)");
        });
    });
}

}  // namespace blit
