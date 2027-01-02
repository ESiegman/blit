// An earlier build chosen in one way, for every tab of the binary inspector
// that compares two (Size, Compare and ABI): those kept of the program
// (keptbuilds.hpp), any file, or a commit, in one list. A commit's that was
// kept is taken as it is; any other's is built in a clone of the repository
// kept in blit's cache (binabi.hpp's abi_commit_build says how), in a
// terminal tab where it can be watched and stopped, and kept in its turn:
// the project itself is not touched. And the keeping: what each build that
// went well made, at the commit its sources were.
#include <algorithm>
#include <ctime>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "appbinary.hpp"
#include "binabi.hpp"
#include "bininspect.hpp"
#include "build.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "hops.hpp"
#include "keptbuilds.hpp"
#include "remote.hpp"
#include "revisions.hpp"
#include "runfeed.hpp"
#include "shell.hpp"
#include "sourcegit.hpp"
#include "strutil.hpp"
#include "treehost.hpp"

namespace blit {

namespace {

constexpr const char* kCommits = "300";  // (listed where the Git tab's are not there to list; any other is typed)
constexpr size_t kLibraries = 8;         // that one build made, kept with its program

std::string_view first_line(std::string_view s) { return str_trim(s.substr(0, s.find('\n'))); }

// Where the command that builds a repository's commits is kept.
std::string kept_command(const std::string& top) { return project_state(top, "abi") + "/build-command"; }

// A program as the project names it: its path from the folder, or a whole one.
std::string named_in(const std::string& root, const std::string& file) { return file.starts_with(root + "/") ? file.substr(root.size() + 1) : file; }

// The maps a blit before kept of a board's builds (appbinsize.cpp's, then).
std::string maps_dir(const std::string& root, const std::string& config) {
    std::string c = config.empty() ? std::string("firmware") : config;
    for (char& ch : c)
        if (ch == '/' || ch == '\\' || ch == ' ') ch = '_';
    return project_state(root, "sizes") + "/" + c;
}

// The commit `b`'s sources are at: what it is called.
void commit_read(const GitRunner& git, KeptBuild* b) {
    std::string out;
    if (!git || b->commit.empty() || git({"log", "-n", "1", "--no-show-signature", "--format=%h%x09%s", b->commit}, {}, &out) != 0) return;
    const std::string_view line = first_line(out);
    const size_t tab = line.find('\t');
    b->short_commit = line.substr(0, tab);
    if (tab != std::string_view::npos) b->subject = line.substr(tab + 1);
}

// Files just written (or all of them, each since it was: `started` 0) kept
// as builds of the sources there are now. Why one is not, where it is not.
std::string keep_files(const std::string& root, const std::vector<std::string>& files, i64 started, u64 limit, const std::stop_token& stop) {
    const std::string dir = kept_builds_dir(root), top = repository_of(root);
    std::string wrong;
    SourceState sources;
    i64 read_since = -1;
    for (const std::string& file : files) {
        const i64 written = file_stamp(file) / 1'000'000'000;
        if (written <= 0 || written < started) continue;  // (not what this build made: of sources nobody can tell)
        KeptBuild b, kept;
        if (const i64 since = started ? started : written; since != read_since) sources = run_sources(root, since, stop), read_since = since;
        b.program = named_in(root, file), b.sources = sources, b.at = written;
        if (sources.known) {
            b.commit = sources.base, b.clean = sources.clean(), b.branch = git_head_read(top).branch;
            commit_read(git_of(top, stop), &b);
        }
        std::string why;
        if (!kept_build_add(dir, std::move(b), file, bin_own_map(file, nullptr, stop), limit, stop, &kept, &why) && !stop.stop_requested()) wrong = named_in(root, file) + ": " + why;
    }
    return wrong;
}

}  // namespace

// What is chosen from, and for which tab of which file.
struct BinaryFeature::Earlier {
    std::string file, tab, prompt;
    std::string root, program, dir;  // the project, the file as it names it, and where its builds are kept
    std::string top;                 // the repository ("": none)
    bool known = false;              // it is the one the Git tab has read
    std::vector<KeptBuild> kept;     // those to offer
    std::vector<KeptBuild> all;      // of every program, this very build too
    std::vector<std::pair<std::string, std::string>> commits;  // (not known: a revision, and its row)
    AbiCommitBuild build;
    std::string command;             // what builds a commit ("": nothing is known to)

    std::string name(const std::string& at) const { return std::string(path_base(file)) + " at " + at; }
    std::vector<std::string> rows() const {
        std::vector<std::string> out;
        for (const KeptBuild& b : kept) out.push_back(kept_build_row(b, program, static_cast<i64>(std::time(nullptr))));
        out.push_back("Another file\xE2\x80\xA6");
        return out;
    }
    // A file typed, from where a person may mean it ("": there is none).
    std::string typed_file(const std::string& typed) const {
        const std::string t(str_trim(typed));
        if (t.empty() || is_remote(t)) return {};
        for (const std::string& in : {parent_of(file), root})
            if (std::string p = typed_path(in, t); fs_kind(p) == 1) return p;
        return {};
    }
    std::string footer() const {
        if (top.empty()) return "In no git repository: there are no commits to build";
        return command.empty() ? std::string() : "A commit that was not kept is built in a copy, with: " + command;
    }
};

// ---------------------------------------------------------------- the builds kept

void BinaryFeature::built(const std::string& program, i64 started_at) {
    const std::string root = workspace_.build_root();
    const u64 limit = static_cast<u64>(workspace_.config().kept_mb) << 20;
    if (!limit || root.empty() || is_remote(root) || throwaway_path(root)) return;
    std::vector<std::string> files;
    for (const std::string& f : {program.empty() ? program : path_in(root, program), board_elf()})
        if (!f.empty() && !is_remote(f) && std::ranges::find(files, f) == files.end()) files.push_back(f);
    job([this, root, limit, files, started_at](std::stop_token stop) mutable -> std::function<void()> {
        const auto more = [&](std::string f) {
            if (std::ranges::find(files, f) == files.end()) files.push_back(std::move(f));
        };
        // (A library it made, and what was kept before: a second program of the project's.)
        for (std::string& f : built_under(root, {".so", ".dylib"}, 6, kLibraries)) more(std::move(f));
        for (const KeptBuild& b : kept_builds(kept_builds_dir(root)))
            if (!b.program.starts_with('/')) more(root + "/" + b.program);
        return [this, root, why = keep_files(root, files, started_at, limit, stop)] { not_kept_ = {root, why}; };
    });
}

std::string BinaryFeature::keep_shown(const std::string& root, const std::string& file, u64 limit, const std::stop_token& stop) {
    return limit ? keep_files(root, {file}, 0, limit, stop) : std::string();
}

// ---------------------------------------------------------------- the question

void BinaryFeature::earlier(const std::string& file, const std::string& tab, const std::string& prompt) {
    auto e = std::make_shared<Earlier>();
    e->file = file, e->tab = tab, e->prompt = prompt, e->root = workspace_.build_root();
    if (e->root.empty() || is_remote(e->root)) e->root = parent_of(file);
    e->program = named_in(e->root, file);
    // What builds the project, where the file's own build folder does not say;
    // and the maps kept before, for a board's firmware.
    std::string task, in, maps;
    for (const BuildTask& t : build_.build_tasks()) {
        if (t.config && maps.empty() && tab == "Size" && t.elf(e->root) == file) maps = maps_dir(e->root, t.name);
        if (t.config || !(t.def || t.name == "Build" || t.name == "make") || (!task.empty() && !t.def)) continue;
        task = build_.with_build_vars(t.cmd), in = t.cwd.empty() ? e->root : path_in(e->root, t.cwd);
        if (t.def) break;
    }
    const GitSummary seen = repo_.git_summary();
    const std::string git_root = workspace_.config().git && seen.repo && !is_remote(seen.root) ? seen.root : std::string();
    job([this, e, task, in, maps, git_root](std::stop_token stop) -> std::function<void()> {
        e->dir = kept_builds_dir(e->root);
        // (The file's own repository, else, for one built outside it, the project's.)
        if (e->top = repository_of(parent_of(e->file)); e->top.empty()) e->top = repository_of(e->root);
        e->known = !e->top.empty() && repository_of(git_root) == e->top;
        const GitRunner git = git_of(e->top, stop);
        e->all = kept_builds(e->dir);
        kept_builds_settle(e->dir, git, &e->all);
        e->kept = kept_builds_of(e->all, e->program);
        for (KeptBuild& b : kept_maps(maps)) e->kept.push_back(std::move(b));
        // (This very build, kept as it was made: none to compare it with.)
        const std::string map = bin_own_map(e->file, nullptr, stop);
        const auto last = std::ranges::find(e->kept, e->program, &KeptBuild::program);
        const std::string own = last == e->kept.end() ? std::string() : last->id;
        std::erase_if(e->kept, [&](const KeptBuild& b) { return b.file.empty() ? kept_same(b.map, map, stop) : b.id == own && kept_same(b.file, e->file, stop); });
        if (git) {
            e->build = abi_commit_build(e->top, e->root, e->file, task, in, cache_dir());
            e->command = e->build.command;
            if (std::string was; fs_read(kept_command(e->top), &was) && !str_trim(was).empty()) e->command = str_trim(was);
            std::string out;
            if (!e->known && git({"log", "-n", kCommits, "--no-show-signature", "--format=%H%x09%h%x09%D%x09%s%x09%cr"}, {}, &out) == 0)
                for (const std::string_view l : str_split(out, '\n')) {
                    const std::vector<std::string_view> f = str_split(l, '\t');
                    if (f.size() < 5) continue;
                    // (A tag's name says more than a hash: "tag: v1.0, origin/main".)
                    std::string rev(f[0]);
                    if (const size_t at = f[2].find("tag: "); at != std::string_view::npos) rev = f[2].substr(at + 5, f[2].find(',', at) - at - 5);
                    e->commits.emplace_back(std::move(rev), std::string(f[1]) + "  " + std::string(f[3]) + "  \xC2\xB7 " + (f[2].empty() ? "" : std::string(f[2]) + ", ") + std::string(f[4]));
                }
        } else {
            e->top.clear(), e->known = false;
        }
        return [this, e] { earlier_ask(e); };
    });
}

void BinaryFeature::earlier_ask(const std::shared_ptr<Earlier>& e) {
    if (e->top.empty() && e->kept.empty()) return earlier_file(e);
    const auto other = [this, e](size_t i) {
        if (i >= e->kept.size()) return earlier_file(e);
        const KeptBuild& b = e->kept[i];
        earlier_give(e, b, std::string(path_base(e->file)) + (b.commit.empty() ? " of " : " at ") + kept_build_when(b));
    };
    std::string note = e->footer();
    if (not_kept_.first == e->root && !not_kept_.second.empty()) note = "The last build is not among them: " + not_kept_.second;
    if (e->known) {
        RevisionAsk ask;
        ask.prompt = e->prompt, ask.note = note;
        ask.wants.for_git = ask.wants.current = true;
        std::vector<std::string> rows = e->rows();
        for (size_t i = 0; i < rows.size(); ++i) {
            const KeptBuild* const b = i < e->kept.size() ? &e->kept[i] : nullptr;
            ask.others.push_back({std::move(rows[i]), b ? b->commit : std::string(), b ? "Kept as it was built: it is compared at once" : "Any other build of it: a path typed here is one too"});
        }
        ask.chose_other = other;
        ask.reads = [e](const std::string& typed) { return e->typed_file(typed).empty() ? std::string() : "Enter compares with this file"; };
        ask.chose_typed = [this, e](const std::string& typed) { earlier_path(e, e->typed_file(typed)); };
        ask.chose = [this, e](const std::string& rev) { earlier_commit(e, rev); };
        return repo_.git_choose(std::move(ask));
    }
    // (Git is off, or this is not the repository it is in: its last commits, read for this.)
    std::vector<std::string> rows = e->rows();
    for (const auto& [rev, row] : e->commits) rows.push_back(row);
    status_.choose(e->prompt, std::move(rows), [this, e, other](int i) {
        const size_t at = static_cast<size_t>(i), others = e->kept.size() + 1;
        if (i < 0) return;
        if (at < others) other(at);
        else if (at - others < e->commits.size()) earlier_commit(e, e->commits[at - others].first);
    });
    status_.choose_typed([this, e](const std::string& typed) -> std::string {
        if (const std::string file = e->typed_file(typed); !file.empty()) return earlier_path(e, file), std::string();
        std::string why;
        const std::string rev = revision_read(typed, &why);
        if (rev.empty()) return why;
        if (e->top.empty()) return "There is no file " + rev;
        return earlier_commit(e, rev), std::string();
    });
    if (!note.empty()) status_.find_ask_footer(note);
}

void BinaryFeature::earlier_file(const std::shared_ptr<Earlier>& e) {
    status_.ask_file(e->prompt, parent_of(e->file) + "/", [this, e](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        if (is_remote(typed)) return "A file on another machine is not read here: copy it to this one first";
        return earlier_path(e, typed_path(e->root, typed)), std::string();
    });
}

void BinaryFeature::earlier_path(const std::shared_ptr<Earlier>& e, const std::string& path) { give(e->file, e->tab, {.path = path, .name = std::string(path_base(path))}); }

// One kept: its sources are its commit's, wherever it was built.
void BinaryFeature::earlier_give(const std::shared_ptr<Earlier>& e, const KeptBuild& b, const std::string& name) {
    EarlierBuild with{.path = b.file, .map = b.map, .name = name};
    if (b.clean && !e->top.empty()) {
        with.sources = git_address(e->top, b.commit), with.built_in = {e->top, e->build.copy};
        with.sources.pop_back();  // (its "/": a folder's path)
    }
    give(e->file, e->tab, std::move(with));
}

// To the tab, of the file as it is now: behind another, it stays there.
void BinaryFeature::give(const std::string& file, const std::string& tab, EarlierBuild with) {
    open_behind(file, [this, tab, with = std::move(with)](BinView& v) {
        BinTab* const t = v.tab(tab);
        if (!t) return status_.notify(v.name + " has no " + tab + " tab any more", 1);
        v.show(tab);
        t->against(with);
    });
}

// ---------------------------------------------------------------- a commit

void BinaryFeature::earlier_commit(const std::shared_ptr<Earlier>& e, const std::string& rev) {
    const AskRefuse refuse = status_.ask_again();
    job([this, e, rev, refuse](std::stop_token stop) -> std::function<void()> {
        KeptBuild at;
        std::string out;
        const GitRunner git = git_of(e->top, stop);
        if (!git || git({"rev-parse", "--verify", "--quiet", "--end-of-options", rev + "^{commit}"}, {}, &out) != 0 || !is_object_id(first_line(out))) return [rev, refuse] { refuse("There is no file " + rev + ", nor a commit Git knows as that"); };
        at.program = e->program, at.commit = first_line(out), at.clean = true;
        commit_read(git, &at);
        return [this, e, at, name = is_object_id(rev) ? at.short_commit : rev] {
            const KeptBuild* const kept = kept_build_at(e->all, e->program, at.commit);
            if (kept && fs_kind(kept->file) == 1) return earlier_give(e, *kept, e->name(name));
            if (!e->command.empty()) return earlier_build(e, at, name, e->command);
            earlier_build_ask(e, at, name);
        };
    });
}

void BinaryFeature::earlier_build_ask(const std::shared_ptr<Earlier>& e, const KeptBuild& at, const std::string& name) {
    status_.ask("Build " + name + " in a copy of the repository with", e->command, [this, e, at, name](const std::string& typed) {
        if (const std::string words(str_trim(typed)); !words.empty()) earlier_build(e, at, name, words);
    });
}

void BinaryFeature::earlier_build(const std::shared_ptr<Earlier>& e, const KeptBuild& at, const std::string& name, const std::string& command) {
    if (earlier_building_) return status_.notify("Another commit is being built to compare with: its terminal tab says how far it is", 1);
    if (!build_.trusted_to_run(e->top, "What builds " + name, command, "this project's own code")) return;
    const AbiCommitBuild& b = e->build;
    // (Kept only where it is not what blit would propose again.)
    std::string why;
    const std::string keep = kept_command(b.top);
    if (command != b.command || fs_kind(keep) == 1) {
        if (!fs_mkdirs(parent_of(keep), &why) || !fs_write(keep, command == b.command ? std::string() : command + "\n", &why)) status_.notify("The build command is not remembered: " + why, 1);
    }
    e->command = command;
    const std::string script = b.copy + ".sh", cache = b.copy + ".cmake";
    if (!fs_mkdirs(parent_of(script), &why) || !fs_write(script, abi_commit_script(b, at.commit, command, cache), &why) || (!b.cache.empty() && !fs_write(cache, b.cache_text, &why))) return status_.notify(why, 1);
    earlier_building_ = true;
    tasks_.run_command(b.top, "sh " + sh_word(script), "Build " + std::string(path_base(e->file)) + " at " + name, [this, e, at, name](int status) {
        earlier_building_ = false;
        const std::string made = e->build.file;
        if (status != 0 || fs_kind(made) != 1) {
            const std::string says = status != 0 ? name + " did not build, so there is nothing to compare " + std::string(path_base(e->file)) + " with: its terminal tab says why" : name + "'s build made no " + made + " to compare with";
            return status_.notify_act(says, 1, "Change the command", [this, e, at, name] { earlier_build_ask(e, at, name); });
        }
        // Kept, as the project's own builds are: the next time, it is there.
        const u64 limit = static_cast<u64>(workspace_.config().kept_mb) << 20;
        job([this, e, at, name, made, limit](std::stop_token stop) -> std::function<void()> {
            KeptBuild kept;
            std::string no;
            const std::string map = bin_own_map(made, nullptr, stop);
            if (!kept_build_add(e->dir, at, made, map, limit, stop, &kept, &no)) kept = at, kept.file = made, kept.map = map;
            return [this, e, kept, name] { earlier_give(e, kept, e->name(name)); };
        });
    });
}

}  // namespace blit
