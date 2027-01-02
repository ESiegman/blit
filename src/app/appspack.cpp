// A project's Spack environment: a folder's own spack.yaml is active for all
// blit starts there (its builds, runs, tests and terminals, its language
// servers, its debugger) once the folder is trusted, as projenv.hpp's asking
// shell activates it (spack.hpp); "Choose the Spack environment…" takes one
// of Spack's named ones in its place, or none, kept for the project.
#include "appspack.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "cmakeproj.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "spack.hpp"
#include "trust.hpp"

namespace blit {

namespace {

constexpr const char* kChoice = "spack env";  // (cmake_choice's: the project's choices are kept together)

// What the shell that asks for a project's environment runs for it.
std::string setup(const std::string& root, bool* slow) {
    const std::string name = cmake_choice(root, kChoice);
    if (name == kSpackNone) return {};
    // (Its own runs what it names, its packages' recipes: the folder trusted
    // first. One of the user's own, chosen by name, does not need it.)
    if (name == kSpackOwn && folder_held_back(root)) return {};
    *slow = name != kSpackOwn || is_remote(root) || fs_kind(root + "/spack.yaml") == 1;
    return spack_activate_sh(name);
}

[[maybe_unused]] const bool g_set = (project_env_setup(setup), true);

}  // namespace

void SpackFeature::changed(const std::string& root) {
    project_env_forget(root);
    (void)project_env(root);  // (asked now, for what is started next)
    build_.build_changed();
    if (workspace_.config().lsp) code_.restart_servers();
}

void SpackFeature::choose() {
    const std::string at = workspace_.build_root();
    if (at.empty()) return status_.notify("No folder open", 1);
    const std::string root = project_env_root(at);
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    status_.notify("Asking Spack for its environments\xE2\x80\xA6");
    // (The login shell: Spack is often put on the PATH there.)
    const std::string list = spack_find_sh() + "; command -v spack >/dev/null 2>&1 || { echo blit-no-spack; exit 0; }; command spack env list";
    tasks_.host_run(host, {"sh", "-c", "s=\"${SHELL:-/bin/sh}\"; case \"${s##*/}\" in bash|zsh|sh|dash|ksh) ;; *) s=/bin/sh ;; esac; exec \"$s\" -lc " + sh_word(list)}, remote ? std::string() : root,
                    [this, root, host](int, const std::string& out, const std::string&) {
        status_.unnotify("Asking Spack for its environments\xE2\x80\xA6");
        if (out.find("blit-no-spack") != std::string::npos) return status_.notify(not_installed("spack", host) + ": not on the PATH, by SPACK_ROOT, or in ~/spack", 1);
        const std::string now = cmake_choice(root, kChoice);
        const bool own = fs_kind(root + "/spack.yaml") == 1;
        std::vector<std::pair<std::string, std::string>> rows;  // (shown, chosen)
        rows.emplace_back(own ? "This folder's own (spack.yaml)" : "This folder's own, once it has a spack.yaml", kSpackOwn);
        for (const std::string& name : spack_env_names(out))
            if (name != kSpackNone) rows.emplace_back(name, name);
        rows.emplace_back("None", kSpackNone);
        std::vector<std::string> shown;
        for (const auto& [text, name] : rows) shown.push_back(text + (name == now ? "  (now)" : ""));
        status_.choose("Spack environment", std::move(shown), [this, root, rows](int i) {
            if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
            const auto& [text, name] = rows[static_cast<size_t>(i)];
            cmake_choice_set(root, kChoice, name);
            said_.clear();
            changed(root);
            status_.notify(name == kSpackNone ? "No Spack environment for this project" : name == kSpackOwn ? "The folder's own Spack environment, for this project" : "Spack environment " + name + ", for this project");
        });
    }, true);
}

void SpackFeature::env_came() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return;
    for (const std::string& words : project_env(root).said)
        if (said_.insert(root + "\n" + words).second)
            status_.notify(words.starts_with(kSpackMissing) ? not_installed_for("spack", root) + ": " + words.substr(kSpackMissing.size()) : words, 1);
}

void SpackFeature::built(const std::string& cmd) {
    if (cmd.find("spack -D . install") == std::string::npos && cmd.find("spack -D . concretize") == std::string::npos) return;
    said_.clear();
    changed(workspace_.build_root());
}

}  // namespace blit
