#include "paths.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <climits>
#include <cstdlib>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

// Where package managers and languages' own installers put programs: the
// system's folders, and those in the home folder.
constexpr const char* kSystemDirs[] = {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/bin"};
constexpr const char* kHomeDirs[] = {"/.local/bin", "/.cargo/bin", "/go/bin", "/.bun/bin", "/.deno/bin"};

std::string own_path() {
    const char* p = std::getenv("PATH");
    return p ? p : "";
}

}  // namespace

// ---------------------------------------------------------------- the home folder

std::string home_dir() {
    const char* h = std::getenv("HOME");
    if (!h) h = std::getenv("USERPROFILE");  // (Windows' own)
    std::string home = h ? h : "";
    while (home.size() > 1 && home.back() == '/') home.pop_back();
    return home;
}

std::string tilde_path(std::string_view path) {
    const std::string home = home_dir();
    if (home.size() < 2 || !path.starts_with(home) || (path.size() > home.size() && path[home.size()] != '/')) return std::string(path);
    return "~" + std::string(path.substr(home.size()));
}

std::string tilde_text(std::string_view text) {
    const std::string home = home_dir();
    std::string out;
    for (size_t at = 0;;) {
        const size_t p = home.size() < 2 ? std::string_view::npos : text.find(home + "/", at);
        if (p == std::string_view::npos) return out += text.substr(at);
        // (/mnt/home/ann is not home.)
        const char before = p ? text[p - 1] : ' ';
        const bool whole = !std::isalnum(static_cast<unsigned char>(before)) && !std::string_view("_-./~").contains(before);
        out.append(text.substr(at, p - at)).append(whole ? std::string_view("~") : std::string_view(home));
        at = p + home.size();
    }
}

std::string from_tilde(std::string_view path) {
    if (path == "~" || path.starts_with("~/"))
        if (const std::string home = home_dir(); !home.empty()) return home == "/" && path.size() > 1 ? std::string(path.substr(1)) : home + std::string(path.substr(1));
    return std::string(path);
}

std::string short_path(std::string_view path, const std::string* root) {
    if (root && !root->empty() && path.size() > root->size() + 1 && path.starts_with(*root) && path[root->size()] == '/') return std::string(path.substr(root->size() + 1));
    return tilde_path(path);
}

// ---------------------------------------------------------------- programs

bool is_program(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

std::vector<std::string> search_path_dirs(std::string_view value) { return value.empty() ? std::vector<std::string>{} : str_owned(str_split(value, ':')); }

std::string program_on_path(std::string_view name) { return program_on_path(name, own_path()); }

std::string program_on_path(std::string_view name, std::string_view path) {
    if (name.empty()) return {};
    for (const std::string_view dir : str_split(path, ':'))
        if (dir.starts_with('/'))
            if (std::string at = std::string(dir) + "/" + std::string(name); is_program(at)) return at;
    return {};
}

std::string real_path(const std::string& path) {
    char buf[PATH_MAX];
    return ::realpath(path.c_str(), buf) ? std::string(buf) : path;
}

std::vector<std::string> find_on_path(const std::string& name, const std::string& path) {
    std::vector<std::string> out;
    std::set<std::string> dirs;  // (each folder once, by where it really is: /bin is /usr/bin on most Linuxes)
    for (const std::string& d : search_path_dirs(path)) {
        if (!d.starts_with('/') || !dirs.insert(real_path(d)).second) continue;
        if (std::string p = d + "/" + name; is_program(p)) out.push_back(std::move(p));
    }
    return out;
}

std::string path_with_installs(const std::string& path) {
    std::vector<std::string> more;
    // (BLIT_PROGRAM_DIRS: the folders looked in after the PATH instead of
    // these, ":" between them; empty, none, so that a program left off the
    // PATH is not installed, wherever the system keeps it.)
    if (const char* dirs = std::getenv("BLIT_PROGRAM_DIRS")) {
        more = search_path_dirs(dirs);
    } else {
        more.assign(std::begin(kSystemDirs), std::end(kSystemDirs));
        if (const std::string home = home_dir(); !home.empty())
            for (const char* sub : kHomeDirs) more.push_back(home + sub);
    }
    std::string out = path.empty() ? own_path() : path;
    for (const std::string& dir : more)
        if (!dir.empty() && !(":" + out + ":").contains(":" + dir + ":")) out += (out.empty() ? "" : ":") + dir;
    return out;
}

std::string sh_path_with_installs() {
    std::string dirs;
    for (const char* d : kSystemDirs) dirs += std::string(":") + d;
    for (const char* d : kHomeDirs) dirs += std::string(":$HOME") + d;
    return "l=\"${BLIT_PROGRAM_DIRS-" + dirs.substr(1) + "}\"; while [ -n \"$l\" ]; do x=\"${l%%:*}\"; case \"$l\" in *:*) l=\"${l#*:}\";;*) l=\"\";;esac; "
           "case \":$PATH:\" in *\":$x:\"*);;*) [ -d \"$x\" ] && PATH=\"$PATH:$x\";;esac; done; export PATH; ";
}

}  // namespace blit
