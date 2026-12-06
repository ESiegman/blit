#include "trust.hpp"

#include <atomic>
#include <mutex>
#include <set>

#include "remote.hpp"

#include "fsio.hpp"

namespace blit {

namespace {

std::mutex g_mu;
std::set<std::string> g_later;  // "not now", until blit quits
std::atomic<bool> g_on{true};   // trust.projects

std::set<std::string> read_trusted() {
    std::set<std::string> out;
    std::string text;
    if (!fs_read(cache_dir() + "/trusted-folders", &text)) return out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        if (nl > at) out.emplace(text.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}

}  // namespace

bool folder_trusted(const std::string& root) {
    std::lock_guard l(g_mu);
    for (const std::string& t : read_trusted())
        if (root == t || root.starts_with(t + "/")) return true;
    return false;
}

void folder_trust(const std::string& root) {
    std::lock_guard l(g_mu);
    std::set<std::string> all = read_trusted();
    all.insert(root);
    std::string text, err;
    for (const std::string& t : all) text += t + "\n";
    fs_mkdirs(cache_dir(), &err);
    fs_write(cache_dir() + "/trusted-folders", text, &err);
}

std::string folder_work_tree(const std::string& root) {
    if (root.empty() || is_remote(root)) return {};
    std::string dir = root;
    for (int up = 0; up < 64 && !dir.empty(); ++up) {
        if (fs_kind(dir + "/.git")) return dir;
        const std::string parent = parent_of(dir);
        if (parent == dir) break;
        dir = parent;
    }
    return {};
}

bool folder_from_elsewhere(const std::string& root) {
    // (The work tree's .git, up from the folder: a folder, or a file naming
    // where its repository is (a worktree's, a submodule's), whose config is
    // in the common folder.)
    const std::string top = folder_work_tree(root);
    if (top.empty()) return false;
    std::string git = top + "/.git";
    std::string text;
    if (fs_kind(git) == 1 && fs_read(git, &text) && text.starts_with("gitdir:")) {
        std::string to = text.substr(7);
        while (!to.empty() && (to.front() == ' ')) to.erase(0, 1);
        while (!to.empty() && (to.back() == '\n' || to.back() == '\r' || to.back() == ' ')) to.pop_back();
        if (!to.empty() && to[0] != '/') to = parent_of(git) + "/" + to;
        git = to;
        if (std::string common; fs_read(git + "/commondir", &common)) {
            while (!common.empty() && (common.back() == '\n' || common.back() == '\r')) common.pop_back();
            git = common.starts_with("/") ? common : git + "/" + common;
        }
    }
    std::string config;
    if (!fs_read(git + "/config", &config)) return false;
    return config.find("[remote \"") != std::string::npos;
}

bool folder_held_back(const std::string& root) { return g_on.load() && !is_remote(root) && folder_from_elsewhere(root) && !folder_trusted(root); }

void trust_projects_set(bool on) { g_on = on; }

void folder_trust_later(const std::string& root) {
    std::lock_guard l(g_mu);
    g_later.insert(root);
}

bool folder_trust_asked(const std::string& root) {
    std::lock_guard l(g_mu);
    return g_later.contains(root);
}

}  // namespace blit
