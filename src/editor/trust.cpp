#include "trust.hpp"

#include <atomic>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

#include "monocypher.h"
#include "remote.hpp"

#include "fsio.hpp"

namespace blit {

namespace {

std::mutex g_mu;
std::set<std::string> g_later;  // "not now", until blit quits
std::atomic<bool> g_on{true};   // trust.projects

// (The tests' blits: every folder trusted, as trust.projects = false has it,
// but where a test asks for the real thing.)
bool tests_trust_all() {
#if BLIT_DEV
    const char* e = std::getenv("BLIT_TRUST_PROJECTS");
    return e && std::string_view(e) == "0";
#else
    return false;
#endif
}

bool on() { return g_on.load() && !tests_trust_all(); }

// trusted-folders: a folder a line, then a tab and the hash of its .blit
// files as they were trusted (a line with no tab, from before there were
// hashes: the folder trusted, its files to be asked about again).
std::map<std::string, std::string> read_trusted() {
    std::map<std::string, std::string> out;
    std::string text;
    if (!fs_read(cache_dir() + "/trusted-folders", &text)) return out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.empty()) continue;
        const size_t tab = line.find('\t');
        out[line.substr(0, tab)] = tab == std::string::npos ? std::string() : line.substr(tab + 1);
    }
    return out;
}

void write_trusted(const std::map<std::string, std::string>& all) {
    std::string text, err;
    for (const auto& [folder, hash] : all) text += folder + (hash.empty() ? "" : "\t" + hash) + "\n";
    (void)fs_mkdirs(cache_dir(), &err);  // (not remembered: the folder is asked about again next time)
    (void)fs_write(cache_dir() + "/trusted-folders", text, &err);
}

bool inside(const std::string& root, const std::map<std::string, std::string>& all) {
    for (const auto& [t, hash] : all)
        if (root == t || root.starts_with(t.ends_with('/') ? t : t + "/")) return true;
    return false;
}

}  // namespace

bool folder_trusted(const std::string& root) {
    std::lock_guard l(g_mu);
    return !root.empty() && inside(root, read_trusted());
}

void folder_trust(const std::string& root) {
    const std::string hash = folder_scripts_hash(root);
    std::lock_guard l(g_mu);
    std::map<std::string, std::string> all = read_trusted();
    all[root] = hash;
    write_trusted(all);
}

bool folder_held_back(const std::string& root) { return on() && !folder_trusted(root); }

std::string folder_scripts_hash(const std::string& dir, std::string* env_text) {
    std::string init, env;
    const bool has_init = fs_read(dir + "/.blit/init.lua", &init, 16u << 20);
    const bool has_env = fs_read(dir + "/.blit/env", &env, 16u << 20);
    if (env_text) *env_text = has_env ? env : std::string();
    if (!has_init && !has_env) return {};
    // (Each with its length, so that what ends one cannot pass as what begins the other.)
    std::string all;
    all += has_init ? "init.lua " + std::to_string(init.size()) + "\n" + init : std::string("init.lua -\n");
    all += has_env ? "env " + std::to_string(env.size()) + "\n" + env : std::string("env -\n");
    u8 digest[32];
    crypto_blake2b(digest, sizeof digest, reinterpret_cast<const u8*>(all.data()), all.size());
    static const char* const kHex = "0123456789abcdef";
    std::string out;
    for (const u8 b : digest) out += kHex[b >> 4], out += kHex[b & 15];
    return out;
}

bool folder_scripts_ok(const std::string& dir, std::string* env_text) {
    if (env_text) env_text->clear();
    if (!on()) {
        if (env_text) fs_read(dir + "/.blit/env", env_text, 16u << 20);
        return true;
    }
    if (dir.empty() || !folder_trusted(dir)) return false;
    std::string env;
    const std::string hash = folder_scripts_hash(dir, &env);
    bool ok = hash.empty();
    if (!ok) {
        std::lock_guard l(g_mu);
        const std::map<std::string, std::string> all = read_trusted();
        const auto it = all.find(dir);
        ok = it != all.end() && it->second == hash;
    }
    if (ok && env_text) *env_text = std::move(env);
    return ok;
}

void folder_scripts_approve(const std::string& dir) {
    const std::string hash = folder_scripts_hash(dir);
    std::lock_guard l(g_mu);
    std::map<std::string, std::string> all = read_trusted();
    if (!inside(dir, all)) return;  // (not trusted: nothing of it to approve)
    all[dir] = hash;
    write_trusted(all);
}

std::string folder_work_tree(const std::string& root) {
    if (root.empty() || is_remote(root)) return {};
    std::string dir = root;
    for (int up = 0; up < 64 && !dir.empty(); ++up) {
        if (fs_kind(dir + "/.git") || fs_kind(dir + "/.jj")) return dir;
        const std::string parent = parent_of(dir);
        if (parent == dir) break;
        dir = parent;
    }
    return {};
}

std::string trust_top(const std::string& dir) {
    const std::string top = folder_work_tree(dir);
    // (Not the home folder's, a dotfiles repository: trusting a project in
    // it would trust every folder under home, downloads too.)
    const char* home = std::getenv("HOME");
    if (top.empty() || top == "/" || (home && *home && top == home)) return dir;
    return top;
}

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
