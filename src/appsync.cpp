// Sync instead of an agent (sync.hpp): with .blit/sync.json in the folder,
// each file saved is copied to the machine it names (rsync over ssh); "Sync
// the folder to its machine (rsync)" copies the whole folder; "Build on the
// synced machine" and "Run on the synced machine" sync it, then run its
// build or its program there, in the folder, over ssh.
#include "app.hpp"
#include "fsio.hpp"
#include "sync.hpp"

namespace blit {

namespace {

const char* kSyncTemplate =
    "{\n"
    "  \"host\": \"me@board\",\n"
    "  \"path\": \"~/project\",\n"
    "  \"exclude\": [\".git\", \".blit\", \"build\", \"node_modules\", \".venv\", \"__pycache__\"],\n"
    "  \"delete\": false,\n"
    "  \"on_save\": true,\n"
    "  \"build\": \"make -j4\",\n"
    "  \"run\": \"./app\"\n"
    "}\n";

}  // namespace

// The folder's sync settings: false (and why) if it has none or they are wrong.
bool App::sync_plan(std::string* root, SyncPlan* p, std::string* why) {
    *root = build_root();
    if (root->empty() || is_remote(*root)) return *why = "Sync copies a folder on this machine to another", false;
    std::string text;
    if (!fs_read(*root + "/.blit/sync.json", &text, 1u << 20)) return *why = "No .blit/sync.json in the folder (\"Edit the sync settings\" makes one)", false;
    if (!sync_read(text, p, why)) return *why = ".blit/sync.json: " + *why, false;
    return true;
}

void App::sync_saved(const std::string& path) {
    const std::string root = build_root();
    if (root.empty() || is_remote(root) || !path.starts_with(root + "/")) return;
    std::string text, why;
    SyncPlan p;
    if (!fs_read(root + "/.blit/sync.json", &text, 1u << 20) || !sync_read(text, &p, &why) || !p.on_save) return;
    const std::string rel = path.substr(root.size() + 1);
    if (rel == ".blit/sync.json" || sync_excluded(p, rel)) return;
    ++sync_busy_;
    host_run({}, {"sh", "-c", sync_file_command(p, root, rel)}, root, [this, rel, host = p.host](int code, const std::string&, const std::string& err) {
        --sync_busy_;
        if (code == 0) {
            sync_failing_ = false;
            return;
        }
        // (Said once, until a copy goes again: not at each save.)
        if (sync_failing_) return;
        sync_failing_ = true;
        std::string e = err;
        while (!e.empty() && (e.back() == '\n' || e.back() == '\r')) e.pop_back();
        if (code == 127) e = "rsync is not installed (here, or on " + host + ")";
        notify("Not synced to " + host + ": " + rel + (e.empty() ? "" : " (" + e.substr(e.rfind('\n') == std::string::npos ? 0 : e.rfind('\n') + 1) + ")"), 1);
    });
}

void App::sync_all() {
    std::string root, why;
    SyncPlan p;
    if (!sync_plan(&root, &p, &why)) return notify(why, 1);
    build_command(root, sync_all_command(p, root), "Sync to " + p.host);
}

void App::sync_build() {
    std::string root, why;
    SyncPlan p;
    if (!sync_plan(&root, &p, &why)) return notify(why, 1);
    if (p.build.empty()) return notify(".blit/sync.json names no \"build\" to run on " + p.host, 1);
    build_command(root, sync_remote_command(p, root, p.build, true), "Build on " + p.host);
}

void App::sync_run() {
    std::string root, why;
    SyncPlan p;
    if (!sync_plan(&root, &p, &why)) return notify(why, 1);
    if (p.run.empty()) return notify(".blit/sync.json names no \"run\" to run on " + p.host, 1);
    term_open(root, sync_remote_command(p, root, p.run, true), "Run on " + p.host);
}

void App::sync_settings() {
    const std::string root = build_root();
    if (root.empty() || is_remote(root)) return notify("Sync copies a folder on this machine to another", 1);
    const std::string file = root + "/.blit/sync.json";
    std::string why;
    if (fs_kind(file) != 1 && (!fs_mkdirs(root + "/.blit", &why) || !fs_write(file, kSyncTemplate, &why))) return notify("Cannot write " + file + ": " + why, 1);
    open_path(file.c_str());
}

}  // namespace blit
