#include "matlab.hpp"

#include <algorithm>
#include <climits>
#include <functional>
#include <cstdlib>
#include <mutex>

#if !defined(_WIN32)
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace blit {

namespace {

#if !defined(_WIN32)
bool is_file(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(p.c_str(), X_OK) == 0;
}

// A release's name, R2025b, as a key that sorts by when it came: 2025 then b.
bool release_name(std::string_view n) {
    return n.size() == 6 && n[0] == 'R' && std::all_of(n.begin() + 1, n.begin() + 5, [](char c) { return c >= '0' && c <= '9'; }) && (n[5] == 'a' || n[5] == 'b');
}

// The newest release in `dir`, whose entries are named `prefix` R20xxy `suffix`; "" if none.
std::string newest(const std::string& dir, std::string_view prefix, std::string_view suffix) {
    DIR* d = opendir(dir.c_str());
    if (!d) return {};
    std::string best, best_name;
    while (const dirent* e = readdir(d)) {
        const std::string_view n = e->d_name;
        if (!n.starts_with(prefix) || !n.ends_with(suffix) || n.size() < prefix.size() + suffix.size()) continue;
        const std::string_view rel = n.substr(prefix.size(), n.size() - prefix.size() - suffix.size());
        if (!release_name(rel)) continue;
        const std::string root = dir + "/" + std::string(n);
        if (!is_file(root + "/bin/matlab")) continue;
        if (best_name.empty() || rel > best_name) best_name = std::string(rel), best = root;
    }
    closedir(d);
    return best;
}
#endif

}  // namespace

std::string matlab_root_fresh(const std::string& path_env) {
#if defined(_WIN32)
    (void)path_env;
    return {};
#else
    // `matlab` on the PATH: MATLAB's own bin/matlab, or a link to it.
    std::string_view rest = path_env;
    while (!rest.empty()) {
        const size_t colon = rest.find(':');
        const std::string dir(rest.substr(0, colon));
        rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
        if (dir.empty()) continue;
        const std::string p = dir + "/matlab";
        if (!is_file(p)) continue;
        char real[PATH_MAX];
        if (!realpath(p.c_str(), real)) continue;
        std::string r = real;
        if (r.ends_with("/bin/matlab")) {
            r.resize(r.size() - 11);
            if (is_file(r + "/bin/matlab")) return r;
        }
        // (a script of someone's own that runs it: its folder, if it is in one)
        if (const size_t slash = r.rfind('/'); slash != std::string::npos && slash > 0) {
            const std::string up = r.substr(0, slash);
            if (up.ends_with("/bin") && is_file(up.substr(0, up.size() - 4) + "/bin/matlab")) return up.substr(0, up.size() - 4);
        }
    }
    // (The tests' (lsp.cpp): what is not on their PATH is not installed. A real MATLAB would be started, and ask its user to sign in.)
    if (std::getenv("BLIT_PROGRAM_DIRS")) return {};
    std::string found;
#if defined(__APPLE__)
    found = newest("/Applications", "MATLAB_", ".app");
#else
    for (const char* dir : {"/usr/local/MATLAB", "/opt/MATLAB"})
        if (found.empty()) found = newest(dir, "", "");
#endif
    if (found.empty())
        if (const char* home = std::getenv("HOME"); home && *home) found = newest(std::string(home) + "/MATLAB", "", "");
    return found;
#endif
}

namespace {
std::mutex pin_mu;
std::string pin_said, pin_root;  // (pin_mu) the pin, and the MATLAB it is
}  // namespace

std::vector<MatlabInstall> matlab_installs(const std::string& path_env, const std::string& home) {
    std::vector<MatlabInstall> out;
#if !defined(_WIN32)
    auto add = [&](const std::string& root, bool on_path) {
        for (MatlabInstall& m : out)
            if (m.root == root) return void(m.on_path |= on_path);
        std::string name = root.substr(root.find_last_of('/') + 1);
        if (name.starts_with("MATLAB_")) name.erase(0, 7);
        if (name.ends_with(".app")) name.resize(name.size() - 4);
        out.push_back({release_name(name) ? name : std::string("MATLAB"), root, on_path});
    };
    if (const std::string first = matlab_root_fresh(path_env); !first.empty()) {
        // (only the PATH's: matlab_root_fresh looks in the usual places too when the PATH has none)
        std::string_view rest = path_env;
        bool found = false;
        while (!rest.empty() && !found) {
            const size_t colon = rest.find(':');
            const std::string dir(rest.substr(0, colon));
            rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
            found = !dir.empty() && is_file(dir + "/matlab");
        }
        if (found) add(first, true);
    }
    auto each = [&](const std::string& dir, std::string_view prefix, std::string_view suffix) {
        DIR* d = opendir(dir.c_str());
        if (!d) return;
        std::vector<std::string> names;
        while (const dirent* e = readdir(d)) {
            const std::string_view n = e->d_name;
            if (!n.starts_with(prefix) || !n.ends_with(suffix) || n.size() < prefix.size() + suffix.size()) continue;
            if (!release_name(n.substr(prefix.size(), n.size() - prefix.size() - suffix.size()))) continue;
            if (is_file(dir + "/" + std::string(n) + "/bin/matlab")) names.emplace_back(n);
        }
        closedir(d);
        std::ranges::sort(names, std::greater<>());
        for (const std::string& n : names) add(dir + "/" + n, false);
    };
#if defined(__APPLE__)
    each("/Applications", "MATLAB_", ".app");
    if (!home.empty()) each(home + "/Applications", "MATLAB_", ".app");
#endif
    for (const char* dir : {"/usr/local/MATLAB", "/opt/MATLAB"}) each(dir, "", "");
    if (!home.empty()) {
        each(home + "/MATLAB", "", "");
        each(home + "/.local/MATLAB", "", "");
    }
    // (Newest first, the PATH's first among the same release.)
    std::ranges::stable_sort(out, [](const MatlabInstall& a, const MatlabInstall& b) { return a.release != b.release ? a.release > b.release : a.on_path > b.on_path; });
#else
    (void)path_env;
    (void)home;
#endif
    return out;
}

bool matlab_pin(const std::string& pin) {
    std::string root;
    if (!pin.empty()) {
        const char* path = std::getenv("PATH");
        const char* home = std::getenv("HOME");
        for (const MatlabInstall& m : matlab_installs(path ? path : "", home ? home : ""))
            if (m.release == pin || m.root == pin) {
                root = m.root;
                break;
            }
#if !defined(_WIN32)
        if (root.empty() && pin.find('/') != std::string::npos && is_file(pin + "/bin/matlab")) root = pin;
#endif
    }
    std::lock_guard lock(pin_mu);
    pin_said = pin;
    pin_root = root;
    return pin.empty() || !root.empty();
}

std::string matlab_pinned() {
    std::lock_guard lock(pin_mu);
    return pin_said;
}

std::string matlab_root() {
    {
        std::lock_guard lock(pin_mu);
        if (!pin_root.empty()) return pin_root;
    }
    static std::once_flag once;
    static std::string root;
    std::call_once(once, [] {
        const char* path = std::getenv("PATH");
        root = matlab_root_fresh(path ? path : "");
    });
    return root;
}

std::string matlab_program() {
    const std::string root = matlab_root();
    return root.empty() ? std::string() : root + "/bin/matlab";
}

size_t matlab_name_length(std::string_view text) {
    auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
    size_t n = 0;
    while (n < text.size()) {
        if (word(text[n])) {
            ++n;
        } else if ((text[n] == '.' || text[n] == '/' || text[n] == '>') && n > 0 && word(text[n - 1]) && n + 1 < text.size() && word(text[n + 1])) {
            ++n;
        } else {
            break;
        }
    }
    return n;
}

std::vector<std::string> matlab_name_files(std::string_view name) {
    std::vector<std::string> out;
    if (name.empty() || matlab_name_length(name) != name.size()) return out;
    // (a local function's file is its file: "solve>helper")
    if (const size_t gt = name.find('>'); gt != std::string_view::npos) name = name.substr(0, gt);
    // Its parts: packages (+pkg), then a class or a function, then a method.
    std::vector<std::string> parts;
    for (size_t at = 0; at <= name.size();) {
        const size_t sep = name.find_first_of("./", at);
        parts.emplace_back(name.substr(at, sep == std::string_view::npos ? std::string_view::npos : sep - at));
        if (sep == std::string_view::npos) break;
        at = sep + 1;
    }
    auto add = [&](std::string f) {
        if (std::ranges::find(out, f) == out.end()) out.push_back(std::move(f));
    };
    // Each split of the parts into packages and what is in them: "a.b.c"
    // is a/b/c's function c in packages a and b (+a/+b/c.m), class b's
    // method c (+a/b.m, +a/@b/c.m), or class a's method b.c (no).
    for (size_t pk = parts.size(); pk-- > 0;) {
        std::string pkgs;
        for (size_t i = 0; i < pk; ++i) pkgs += "+" + parts[i] + "/";
        const size_t left = parts.size() - pk;
        if (left == 1) add(pkgs + parts[pk] + ".m");
        if (left == 2) {
            add(pkgs + parts[pk] + ".m");
            add(pkgs + "@" + parts[pk] + "/" + parts[pk + 1] + ".m");
            add(pkgs + "@" + parts[pk] + "/" + parts[pk] + ".m");
        }
    }
    return out;
}

std::string mex_statement(std::string_view source, std::string_view outdir) {
    auto q = [](std::string_view v) {
        std::string out = "'";
        for (const char c : v) out += c == '\'' ? std::string("''") : std::string(1, c);
        return out + "'";
    };
    std::string dir(outdir);
    if (dir.empty()) {
        const size_t slash = source.rfind('/');
        dir = slash == std::string_view::npos ? std::string(".") : std::string(source.substr(0, slash ? slash : 1));
    }
    return "mex -g -outdir " + q(dir) + " " + q(source);
}

}  // namespace blit
