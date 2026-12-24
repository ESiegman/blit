#include "jsproject.hpp"

#include <algorithm>
#include <filesystem>

#include <sys/stat.h>
#include <unistd.h>

#include "json.hpp"
#include "trust.hpp"

namespace blit {

namespace {

bool there(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

std::string above(const std::string& dir) {
    const size_t slash = dir.rfind('/');
    return slash == std::string::npos || dir == "/" ? std::string() : slash == 0 ? std::string("/") : dir.substr(0, slash);
}

// The folder as a whole path (`blit src/a.ts` names it from where blit was started).
std::string whole(const std::string& dir) {
    if (dir.starts_with('/')) return dir;
    std::error_code ec;
    std::string full = std::filesystem::absolute(dir.empty() ? "." : dir, ec).lexically_normal().string();
    while (full.size() > 1 && full.ends_with('/')) full.pop_back();
    return ec ? dir : full;
}

struct Lock {
    const char* file;
    const char* command;
};
constexpr Lock kLocks[] = {{"pnpm-lock.yaml", "pnpm install"}, {"yarn.lock", "yarn install"}, {"bun.lock", "bun install"},
                           {"bun.lockb", "bun install"},       {"package-lock.json", "npm install"}};

const Lock* lock_in(const std::string& dir) {
    for (const Lock& l : kLocks)
        if (there(dir + "/" + l.file)) return &l;
    return nullptr;
}

// The folders from `dir` up to the project's topmost.
std::vector<std::string> folders(const std::string& dir) {
    std::vector<std::string> out;
    const std::string top = js_top(dir);
    for (std::string d = whole(dir); !d.empty(); d = above(d)) {
        out.push_back(d);
        if (d == top) break;
    }
    return out;
}

}  // namespace

std::string js_package_dir(const std::string& dir) {
    for (std::string d = whole(dir); !d.empty(); d = above(d))
        if (there(d + "/package.json")) return d;
    return {};
}

std::string js_top(const std::string& dir) {
    std::string top = whole(dir);
    for (std::string d = top; !d.empty(); d = above(d)) {
        if (there(d + "/package.json")) top = d;
        if (lock_in(d) || there(d + "/.git") || there(d + "/.jj")) return d;
    }
    return top;
}

std::string js_bin_path(const std::string& dir) {
    std::string out;
    for (const std::string& d : folders(dir))
        if (const std::string bin = d + "/node_modules/.bin"; there(bin) && !folder_held_back(d)) out += (out.empty() ? "" : ":") + bin;
    return out;
}

std::string js_program(const std::string& dir, std::string_view name) {
    for (const std::string& d : folders(dir))
        if (const std::string p = d + "/node_modules/.bin/" + std::string(name); ::access(p.c_str(), X_OK) == 0) return p;
    return {};
}

std::string js_package(const std::string& dir, std::string_view name) {
    for (const std::string& d : folders(dir))
        if (const std::string p = d + "/node_modules/" + std::string(name); there(p + "/package.json")) return p;
    return {};
}

std::string js_install_command(const std::string& dir) {
    for (const std::string& d : folders(dir))
        if (const Lock* l = lock_in(d)) return l->command;
    return "npm install";
}

bool js_file(std::string_view path) {
    if (path.ends_with(".d.ts") || path.ends_with(".d.mts") || path.ends_with(".d.cts")) return false;
    return std::ranges::any_of(std::initializer_list<std::string_view>{".js", ".mjs", ".cjs", ".jsx", ".ts", ".mts", ".cts", ".tsx"},
                               [&](std::string_view e) { return path.ends_with(e); });
}

bool PackageJson::has(std::string_view package) const { return std::ranges::find(packages, package) != packages.end(); }

bool parse_package_json(std::string_view text, PackageJson* out) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object()) return false;
    const json::Value root = doc.root();
    out->name = root["name"].str();
    for (const json::Value m : root) out->keys.emplace_back(m.key());
    for (const char* kind : {"dependencies", "devDependencies", "peerDependencies", "optionalDependencies"})
        if (const json::Value deps = root[kind]; deps.is_object())
            for (const json::Value m : deps) out->packages.emplace_back(m.key());
    // (["packages/*"], or Yarn's {"packages": ["packages/*"]})
    json::Value w = root["workspaces"];
    if (w.is_object()) w = w["packages"];
    if (w.is_array())
        for (const json::Value m : w) out->workspaces.emplace_back(m.str());
    return true;
}

}  // namespace blit
