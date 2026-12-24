// What a build on another machine made, brought here (artifactsync.hpp has
// the rules and the copying, done on a worker): fetched once a task there
// has gone well, where the project's .blit/sync.toml says which files, and
// when asked. One fetch runs at a time; a build that ends during one is
// fetched after it. Flashing fetches for itself (appflash.cpp), as it may
// not go on with files that could not be.
#include "appartifacts.hpp"

#include <utility>

#include "artifactsync.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "trust.hpp"

namespace blit {

void ArtifactsFeature::built(const std::string& task, const std::string& kind, const std::string& dir) {
    const std::string root = workspace_.build_root();
    if (!is_remote(root) || (dir != root && !dir.starts_with(root + "/")) || !sync_after(build_.sync_rules(), task, kind)) return;
    if (running_) again_ = root;
    else start(false);
}

void ArtifactsFeature::fetch() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open a folder first");
    if (!is_remote(root)) return status_.notify("The project is on this machine: there is nothing to fetch");
    if (!build_.built_for(root)) {  // (the rules are read with the folder's tasks)
        waiting_ = true;
        return build_.when_built([this] {
            waiting_ = false;
            fetch();
        });
    }
    const SyncRules& r = build_.sync_rules();
    if (!r.problem.empty()) return status_.notify(r.problem, 1);
    if (r.files.empty()) return status_.notify_act(std::string(kSyncRules) + " says which files a build there sends back: this project names none", 0, "Choose them", [this] { rules(); });
    if (running_) return status_.notify("The build's files are being fetched already");
    start(true);
}

void ArtifactsFeature::start(bool asked) {
    const std::string root = workspace_.build_root();
    const SyncRules r = build_.sync_rules();
    // (A folder of its choosing on this machine, and files put there: only for a project that is trusted.)
    if (!r.to.empty() && folder_held_back(root))
        return status_.notify("Not fetched: " + std::string(kSyncRules) + " puts files in " + r.to + ", which waits until the folder is trusted (\"Trust this folder\")", 1);
    running_ = true;
    tasks_.job([this, root, r, asked](std::stop_token stop) -> std::function<void()> {
        SyncDone d = sync_fetch(root, r, {}, stop);
        return [this, root, asked, to = r.to, d = std::move(d)] {
            running_ = false;
            std::string host, there;
            split_remote(root, &host, &there);
            std::string said = sync_said(d, host);
            if (!d.copied.empty() && !to.empty()) said += ", in " + to;
            if (asked || !d.why.empty() || !d.copied.empty() || !d.removed.empty()) status_.notify(said, d.why.empty() ? 0 : 1);
            if (std::exchange(again_, {}) == workspace_.build_root() && !build_.sync_rules().files.empty()) start(false);
        };
    });
}

// The rules opened, written first (with each key explained) where there are none.
void ArtifactsFeature::rules() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open a folder first");
    if (!is_remote(root)) return status_.notify("The project is on this machine: its builds send nothing back");
    tasks_.job([this, root](std::stop_token) -> std::function<void()> {
        const std::string path = root + "/" + kSyncRules;
        std::string why;
        if (fs_kind(path) != 1 && (!fs_mkdirs(root + "/.blit", &why) || !fs_write(path, sync_template(), &why)))
            return [this, path, why] { status_.notify("Cannot write " + path + ": " + why, 1); };
        return [this, path] {
            docs_.open_file(path);
            build_.build_changed();
        };
    });
}

}  // namespace blit
