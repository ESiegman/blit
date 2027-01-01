// "Check the ABI against an earlier commit…" and "…against another
// build…": a library's ABI tab in the binary inspector (binabitab.cpp). A
// commit's build is made in a clone of the repository kept in blit's cache
// (binabi.hpp's abi_commit_build says how), in a terminal tab where it can
// be watched and stopped; the project itself is not touched. The command
// that builds it is shown first, to be changed, and remembered.
#include <algorithm>

#include "appbinary.hpp"
#include "binabi.hpp"
#include "bininspect.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kCommits = 300;  // (listed; any other is typed)

std::string_view first_line(std::string_view s) { return str_trim(s.substr(0, s.find('\n'))); }

// Where the command that builds a repository's commits is kept.
std::string kept_command(const std::string& top) { return project_state(top, "abi") + "/build-command"; }

}  // namespace

// The library a command is on: the inspector's in front, the file in
// front, the project's one, else one of them chosen or a file.
void BinaryFeature::abi_file(const std::string& prompt, std::function<void(const std::string&)> go) {
    std::string here;
    if (front_view(&here) && !here.empty()) return go(here);
    if (here = docs_.front_path(); reads(here)) return go(here);
    const std::string root = workspace_.build_root();
    constexpr const char* kAway = "A library on another machine is not read here: copy it to this one first";
    if (is_remote(root)) return status_.notify(kAway, 1);
    std::vector<std::string> found = files_under(root, {".so"}, 6, 200);
    if (found.size() == 1) return go(found.front());
    if (!found.empty()) {
        std::vector<std::string> rows;
        for (const std::string& f : found) rows.push_back(f.substr(root.size() + 1));
        return status_.choose(prompt, std::move(rows), [found, go](int i) {
            if (i >= 0) go(found[static_cast<size_t>(i)]);
        });
    }
    status_.ask_file(prompt + " (an ELF library or object)", root + "/", [this, root, go](const std::string& typed) -> std::string {
        if (is_remote(typed)) return kAway;
        if (!typed.empty()) go(typed_path(root, typed));
        return {};
    });
}

void BinaryFeature::abi_ask(bool commit) {
    abi_file("Check the ABI of", [this, commit](const std::string& file) {
        const auto start = [this, commit, file] {
            open(file, [this, commit, file](BinView& v) {
                if (!v.tab("ABI")) return status_.notify(std::string(path_base(file)) + ": the ABI checkers read ELF libraries and objects", 1);
                v.show("ABI");
                if (commit) abi_commit(file);
                else v.key({'c', false, 0, 0});
            });
        };
        // (Against a commit it is the project as it is now that is checked: built first.)
        if (commit && file.starts_with(workspace_.build_root() + "/")) build_.build_first("the ABI check", start);
        else start();
    });
}

// A commit chosen from the last ones, the branches' and tags' names on
// theirs, or any that git knows by what is typed.
void BinaryFeature::abi_commit(const std::string& file) {
    if (file.empty()) return;
    // (The file's own repository, else, for one built outside it, the project's.)
    const std::string root = workspace_.build_root(), script =
        "cd \"$1\" 2>/dev/null && top=$(git rev-parse --show-toplevel 2>/dev/null) || { cd \"$2\" && top=$(git rev-parse --show-toplevel) || exit 1; }\n"
        "printf '%s\\n' \"$top\"; cd \"$top\" && git log -n " + std::to_string(kCommits) + " --format='%H%x09%h%x09%D%x09%s%x09%cr'";
    tasks_.host_run({}, {"sh", "-c", script, "sh", parent_of(file), root}, {}, [this, file](int status, const std::string& out, const std::string& err) {
        const std::string top(first_line(out));
        if (status != 0 || top.empty()) return status_.notify(std::string(path_base(file)) + " is in no git repository, so there is no commit to check it against" + (err.empty() ? "" : ": " + std::string(first_line(err))), 1);
        struct Commit {
            std::string hash, name;
        };
        std::vector<Commit> commits;
        std::vector<std::string> rows;
        const std::string_view all = out;
        for (const std::string_view l : str_split(all.substr(std::min(all.size(), all.find('\n') + 1)), '\n')) {
            const std::vector<std::string_view> f = str_split(l, '\t');
            if (f.size() < 5) continue;
            // (A tag's name says more than a hash: "tag: v1.0, origin/main".)
            std::string name(f[1]);
            if (const size_t at = f[2].find("tag: "); at != std::string_view::npos) name = f[2].substr(at + 5, f[2].find(',', at) - at - 5);
            commits.push_back({std::string(f[0]), name});
            rows.push_back(std::string(f[1]) + "  " + std::string(f[3]) + "  \xC2\xB7 " + (f[2].empty() ? "" : std::string(f[2]) + ", ") + std::string(f[4]));
        }
        status_.choose("Check the ABI of " + std::string(path_base(file)) + " against (a commit, a tag or a branch)", std::move(rows), [this, file, top, commits](int i) {
            if (i >= 0 && static_cast<size_t>(i) < commits.size()) abi_build(file, top, commits[static_cast<size_t>(i)].hash, commits[static_cast<size_t>(i)].name);
        });
        status_.choose_typed([this, file, top](const std::string& typed) {
            const std::string rev(str_trim(typed));
            if (rev.empty()) return;
            const AskRefuse refuse = status_.ask_again();
            tasks_.host_run({}, {"git", "-C", top, "rev-parse", "--verify", "--quiet", "--end-of-options", rev + "^{commit}"}, {}, [this, file, top, rev, refuse](int code, const std::string& hash, const std::string&) {
                if (code != 0 || first_line(hash).empty()) return refuse("Git knows no commit called " + rev);
                abi_build(file, top, std::string(first_line(hash)), rev);
            });
        });
    });
}

void BinaryFeature::abi_build(const std::string& file, const std::string& top, const std::string& hash, const std::string& name) {
    const std::string root = workspace_.build_root();
    std::string task, dir;
    for (const BuildTask& t : build_.build_tasks())
        if (!t.config && (task.empty() || t.def) && (t.def || t.name == "Build" || t.name == "make")) {
            task = build_.with_build_vars(t.cmd), dir = t.cwd.empty() ? root : t.cwd.starts_with('/') ? t.cwd : root + "/" + t.cwd;
            if (t.def) break;
        }
    const AbiCommitBuild b = abi_commit_build(top, root, file, task, dir, cache_dir());
    std::string command = b.command, kept;
    if (fs_read(kept_command(top), &kept) && !str_trim(kept).empty()) command = str_trim(kept);
    status_.ask("Build " + name + " in a copy of the repository with", command, [this, file, b, hash, name](const std::string& typed) {
        const std::string words(str_trim(typed));
        if (words.empty()) return;
        abi_run(file, b, hash, name, words);
    });
}

void BinaryFeature::abi_run(const std::string& file, const AbiCommitBuild& b, const std::string& hash, const std::string& name, const std::string& command) {
    if (abi_building_) return status_.notify("Another commit is being built to check the ABI against: its terminal tab says how far it is", 1);
    // (Kept only where it is not what blit would propose again.)
    std::string why;
    const std::string keep = kept_command(b.top);
    if (command != b.command || fs_kind(keep) == 1) {
        if (!fs_mkdirs(parent_of(keep), &why) || !fs_write(keep, command == b.command ? std::string() : command + "\n", &why)) status_.notify("The build command is not remembered: " + why, 1);
    }
    const std::string script = b.copy + ".sh", cache = b.copy + ".cmake";
    if (!fs_mkdirs(parent_of(script), &why) || !fs_write(script, abi_commit_script(b, hash, command, cache), &why) || (!b.cache.empty() && !fs_write(cache, b.cache_text, &why))) return status_.notify(why, 1);
    abi_building_ = true;
    tasks_.run_command(b.top, "sh " + sh_word(script), "Build " + std::string(path_base(file)) + " at " + name, [this, file, b, name](int status) {
        abi_building_ = false;
        if (status != 0) return status_.notify(name + " did not build, so the ABI is not checked: its terminal tab says why", 1);
        if (fs_kind(b.file) != 1) return status_.notify(name + "'s build made no " + b.file + " to compare with", 1);
        const Then check = [this, b, name](BinView& v) {
            BinTab* const t = v.tab("ABI");
            if (!t) return status_.notify(v.name + " is no longer a library the ABI checkers read", 1);
            v.show("ABI");
            static_cast<BinAbiTab*>(t)->put_file(b.file, v.name + " at " + name, b.copy);
        };
        // (Where its tab is behind another, it stays there: what was found is said.)
        open_behind(file, check);
    });
}

}  // namespace blit
