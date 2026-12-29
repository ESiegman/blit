#include "trust.hpp"

#include <atomic>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>

#include "monocypher.h"
#include "remote.hpp"

#include "fsio.hpp"
#include "paths.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

// (Never destroyed: a thread nobody waits for may still be at it as blit ends.)
std::mutex& g_mu = *new std::mutex;
std::set<std::string>& g_later = *new std::set<std::string>;  // "not now", until blit quits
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

constexpr u64 kScriptMost = 16u << 20;  // (a larger one is not read, nor run)
constexpr const char* kScripts[] = {".blit/init.lua", ".blit/local.lua", ".blit/env"};

// trusted-folders: a folder a line, then a tab and its scripts as they were
// trusted ("init.lua=HASH env=HASH"). A line with no tab: none of them yet.
// One hash alone is from before each had its own: init.lua's and env's
// together (old_hash), taken for theirs when it still holds.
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
        out[trust_key(line.substr(0, tab))] = tab == std::string::npos ? std::string() : line.substr(tab + 1);
    }
    return out;
}

bool write_trusted(const std::map<std::string, std::string>& all, std::string* why = nullptr) {
    std::string text, err;
    for (const auto& [folder, hash] : all) text += folder + (hash.empty() ? "" : "\t" + hash) + "\n";
    (void)fs_mkdirs(cache_dir(), &err);  // (not remembered: the folder is asked about again next time)
    const bool ok = fs_write(cache_dir() + "/trusted-folders", text, &err);
    if (!ok && why) *why = err;
    return ok;
}

bool in_folder(const std::string& path, const std::string& folder) { return path == folder || path.starts_with(folder.ends_with('/') ? folder : folder + "/"); }

bool inside(const std::string& root, const std::map<std::string, std::string>& all) {
    for (const auto& [t, hash] : all)
        if (in_folder(root, t)) return true;
    return false;
}

}  // namespace

std::string trust_key(const std::string& path) {
    std::string host, there;
    const bool far = split_remote(path, &host, &there);
    std::string p = far ? there : path;
    const std::string dotted = p + "/";
    if (dotted.find("/./") != std::string::npos || dotted.find("/../") != std::string::npos || p.find("//") != std::string::npos) {
        char real[PATH_MAX];
        if (!far && ::realpath(p.c_str(), real)) p = real;
        else p = std::filesystem::path(p).lexically_normal().string();
    }
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    return far ? path.substr(0, path.size() - there.size()) + p : p;
}

bool folder_trusted(const std::string& root) {
    const std::string key = trust_key(root);
    std::lock_guard l(g_mu);
    return !key.empty() && inside(key, read_trusted());
}

void folder_trust(const std::string& root) {
    const std::string key = trust_key(root);
    std::lock_guard l(g_mu);
    std::map<std::string, std::string> all = read_trusted();
    if (all.try_emplace(key).second) write_trusted(all);
}

std::vector<std::string> folder_trust_covers(const std::string& root) {
    const std::string key = trust_key(root);
    std::vector<std::string> out;
    if (key.empty()) return out;
    std::lock_guard l(g_mu);
    for (const auto& [t, hash] : read_trusted())
        if (in_folder(key, t) || in_folder(t, key)) out.push_back(t);
    return out;
}

bool folder_untrust(const std::string& root, std::string* why) {
    const std::string key = trust_key(root);
    if (key.empty()) return *why = "no folder", false;
    std::lock_guard l(g_mu);
    std::map<std::string, std::string> all = read_trusted();
    std::erase_if(all, [&](const auto& t) { return in_folder(key, t.first) || in_folder(t.first, key); });
    return write_trusted(all, why);
}

bool folder_held_back(const std::string& root) { return on() && !folder_trusted(root); }

namespace {

std::string hash_of(std::string_view text) {
    u8 digest[32];
    crypto_blake2b(digest, sizeof digest, reinterpret_cast<const u8*>(text.data()), text.size());
    static const char* const kHex = "0123456789abcdef";
    std::string out;
    for (const u8 b : digest) out += kHex[b >> 4], out += kHex[b & 15];
    return out;
}

// (init.lua's and env's as one, as trusted-folders had them once.)
std::string old_hash(const std::string& dir) {
    std::string init, env;
    const bool has_init = fs_read(dir + "/.blit/init.lua", &init, 16u << 20);
    const bool has_env = fs_read(dir + "/.blit/env", &env, 16u << 20);
    if (!has_init && !has_env) return {};
    std::string all;
    all += has_init ? "init.lua " + std::to_string(init.size()) + "\n" + init : std::string("init.lua -\n");
    all += has_env ? "env " + std::to_string(env.size()) + "\n" + env : std::string("env -\n");
    return hash_of(all);
}

FolderScripts approved_read(const std::string& kept) {
    FolderScripts out;
    for (size_t at = 0; at < kept.size();) {
        const size_t end = std::min(kept.find(' ', at), kept.size()), eq = kept.find('=', at);
        if (eq < end) out[".blit/" + kept.substr(at, eq - at)] = kept.substr(eq + 1, end - eq - 1);
        at = end + 1;
    }
    return out;
}

std::string approved_text(const FolderScripts& s) {
    std::string out;
    for (const auto& [name, hash] : s) out += (out.empty() ? "" : " ") + name.substr(name.find('/') + 1) + "=" + hash;
    return out;
}

// What is approved of a folder's (key), given what is there now.
FolderScripts approved(const std::string& key, const FolderScripts& now) {
    std::string kept;
    {
        std::lock_guard l(g_mu);
        const std::map<std::string, std::string> all = read_trusted();
        const auto it = all.find(key);
        if (it == all.end()) return {};
        kept = it->second;
    }
    if (kept.empty() || kept.find('=') != std::string::npos) return approved_read(kept);
    FolderScripts was;
    if (kept == old_hash(key)) was = now;
    was.erase(".blit/local.lua");  // (that one was not looked at)
    std::lock_guard l(g_mu);
    std::map<std::string, std::string> all = read_trusted();
    if (all[key] == kept) all[key] = approved_text(was), write_trusted(all);
    return was;
}

}  // namespace

FolderScripts folder_scripts(const std::string& dir, std::string* env_text) {
    FolderScripts out;
    if (env_text) env_text->clear();
    const bool here = !is_remote(dir);
    for (const char* f : kScripts) {
        std::string text;
        const bool env = std::string_view(f).ends_with("/env");
        if (dir.empty() || (!here && !env)) continue;
        if (!fs_read(dir + "/" + f, &text, kScriptMost + 1) || text.size() > kScriptMost) {  // (there, and not to be looked at: it waits, whatever was approved)
            if (fs_kind(dir + "/" + f) == 1) out[f] = {};
            continue;
        }
        out[f] = hash_of(text);
        if (env && env_text) *env_text = std::move(text);
    }
    return out;
}

namespace {

std::vector<std::string> waiting(const std::string& key, std::string* env_text) {
    std::vector<std::string> out;
    const FolderScripts now = folder_scripts(key, env_text);
    if (now.empty() || !on()) return out;
    const bool trusted = folder_trusted(key);
    const FolderScripts was = trusted ? approved(key, now) : FolderScripts{};
    for (const auto& [name, hash] : now) {
        const auto it = was.find(name);
        if (it != was.end() && !hash.empty() && it->second == hash) continue;
        out.push_back(name);
        if (env_text && name == ".blit/env") env_text->clear();
    }
    return out;
}

}  // namespace

std::vector<std::string> folder_scripts_waiting(const std::string& dir) { return waiting(trust_key(dir), nullptr); }

bool folder_script_known(const std::string& dir, const std::string& name) {
    const std::string key = trust_key(dir);
    std::lock_guard l(g_mu);
    const std::map<std::string, std::string> all = read_trusted();
    const auto it = all.find(key);
    return it != all.end() && approved_read(it->second).contains(name);
}

bool folder_scripts_ok(const std::string& dir, std::string* env_text) {
    const std::string key = trust_key(dir);
    const bool ok = waiting(key, env_text).empty();
    return ok && (!on() || folder_trusted(key));
}

void folder_scripts_approve(const std::string& dir, const FolderScripts& seen) {
    if (seen.empty()) return;
    const std::string key = trust_key(dir);
    FolderScripts all_of = approved(key, folder_scripts(key));
    for (const auto& [name, hash] : seen)
        if (!hash.empty()) all_of[name] = hash;
    std::lock_guard l(g_mu);
    std::map<std::string, std::string> all = read_trusted();
    if (!inside(key, all)) return;  // (not trusted: nothing of it to approve)
    all[key] = approved_text(all_of);
    write_trusted(all);
}

std::string folder_work_tree(const std::string& root) {
    if (root.empty() || is_remote(root)) return {};
    std::string dir = trust_key(root);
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
    const std::string home = home_dir();
    if (top.empty() || top == "/" || (!home.empty() && top == trust_key(home))) return trust_key(dir);
    return top;
}

void trust_projects_set(bool on) { g_on = on; }

void folder_trust_later(const std::string& root) {
    const std::string key = trust_key(root);
    std::lock_guard l(g_mu);
    g_later.insert(key);
}

bool folder_trust_asked(const std::string& root) {
    const std::string key = trust_key(root);
    std::lock_guard l(g_mu);
    return g_later.contains(key);
}

bool trust_box_shows(std::string_view text) {
    constexpr size_t kRows = 40, kCols = 100;
    size_t rows = 1, col = 0;
    for (size_t i = 0; i < text.size() && rows <= kRows;) {
        if (text[i] == '\n' || text.substr(i, 2) == "\r\n") {
            i += text[i] == '\n' ? 1 : 2;
            ++rows, col = 0;
            continue;
        }
        const auto [cp, n] = decode_utf8(reinterpret_cast<const u8*>(text.data()) + i, text.size() - i);
        const bool unseen = (cp < 0x20 && cp != '\t') || (cp >= 0x7f && cp < 0xa0) || (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2060 && cp <= 0x206f) || cp == 0xfeff;
        if (unseen || cp == 0xfffd) return false;
        i += n;
        if (++col > kCols) ++rows, col = 1;  // (it wraps there)
    }
    return rows <= kRows;
}

}  // namespace blit
