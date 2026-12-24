#include "matlab.hpp"
#include "shell.hpp"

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
std::string pin_said, pin_root, pin_octave;  // (pin_mu) the pin, and the MATLAB or the Octave it is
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
    std::string root, octave;
    if (pin == "octave" || pin == "Octave") octave = octave_program();
    else if (const std::string base = pin.substr(pin.rfind('/') + 1); pin.starts_with('/') && base.starts_with("octave") && is_file(pin)) octave = pin;
    if (!pin.empty() && octave.empty()) {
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
    pin_octave = octave;
    return pin.empty() || !root.empty() || !octave.empty();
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

std::string octave_program_fresh(const std::string& path_env) {
#if defined(_WIN32)
    (void)path_env;
    return {};
#else
    for (const char* name : {"octave", "octave-cli"}) {
        std::string_view rest = path_env;
        while (!rest.empty()) {
            const size_t colon = rest.find(':');
            const std::string dir(rest.substr(0, colon));
            rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
            if (!dir.empty() && is_file(dir + "/" + name)) return dir + "/" + name;
        }
    }
    if (std::getenv("BLIT_PROGRAM_DIRS")) return {};  // (the tests': as for MATLAB above)
    for (const char* p : {"/opt/homebrew/bin/octave", "/usr/local/bin/octave", "/usr/bin/octave", "/snap/bin/octave"})
        if (is_file(p)) return p;
#if defined(__APPLE__)
    // (Octave's own app: Octave-9.2.0.app, its programs inside.)
    std::string best;
    if (DIR* d = opendir("/Applications")) {
        while (const dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (!n.starts_with("Octave") || !n.ends_with(".app") || (!best.empty() && n <= best)) continue;
            if (is_file("/Applications/" + n + "/Contents/Resources/usr/bin/octave")) best = n;
        }
        closedir(d);
    }
    if (!best.empty()) return "/Applications/" + best + "/Contents/Resources/usr/bin/octave";
#endif
    return {};
#endif
}

std::string octave_program() {
    static std::once_flag once;
    static std::string program;
    std::call_once(once, [] {
        const char* path = std::getenv("PATH");
        program = octave_program_fresh(path ? path : "");
    });
    return program;
}

MatlabRunner matlab_runner() {
    {
        std::lock_guard lock(pin_mu);
        if (!pin_octave.empty()) return {pin_octave, true};
    }
    if (std::string m = matlab_program(); !m.empty()) return {std::move(m), false};
    std::string o = octave_program();
    const bool octave = !o.empty();
    return {std::move(o), octave};
}

namespace {

// Where the shell word that starts at `at` ends: quotes and backslashes read.
size_t shell_word_end(std::string_view s, size_t at) {
    char in = 0;
    for (; at < s.size(); ++at) {
        const char c = s[at];
        if (in) {
            if (c == '\\' && in == '"') ++at;
            else if (c == in) in = 0;
        } else if (c == '\\') {
            ++at;
        } else if (c == '\'' || c == '"') {
            in = c;
        } else if (c == ' ' || c == '\t' || c == '\n' || c == ';' || c == '&' || c == '|' || c == '<' || c == '>' || c == ')') {
            break;
        }
    }
    return std::min(at, s.size());
}

// Each `matlab -batch WORD` of a command, given to `with` as the program
// said and its statement's word; what it gives back is put in its place.
template <class F>
std::string each_batch(const std::string& cmd, const std::string& program, F with) {
    std::string out;
    size_t from = 0;
    for (size_t at = 0; at < cmd.size();) {
        size_t n = 0;
        for (const std::string& w : {std::string("matlab"), program.empty() ? std::string() : sh_word(program)})
            if (!w.empty() && cmd.compare(at, w.size() + 8, w + " -batch ") == 0) n = w.size();
        const bool first = at == 0 || (at >= 3 && cmd.compare(at - 3, 3, "&& ") == 0) || (at >= 2 && cmd.compare(at - 2, 2, "; ") == 0);
        if (!n || !first) {
            ++at;
            continue;
        }
        const size_t word = at + n + 8, end = shell_word_end(cmd, word);
        out += cmd.substr(from, at - from) + with(cmd.substr(word, end - word));
        from = at = end;
    }
    return out + cmd.substr(from);
}

}  // namespace

std::string octave_command(const std::string& cmd, const std::string& program, const std::string& octave, const std::string& helpers) {
    return each_batch(cmd, program, [&](const std::string& statement) {
        if (helpers.empty()) return sh_word(octave) + " --no-gui --quiet --eval " + statement;
        return "BLIT_STATEMENT=" + statement + " " + sh_word(octave) + " --no-gui --quiet -p " + sh_word(helpers) + " --eval blit_run";
    });
}

std::string matlab_or_octave_command(const std::string& cmd) {
    return each_batch(cmd, {}, [](const std::string& statement) {
        return "$(command -v matlab >/dev/null 2>&1 || ! command -v octave >/dev/null 2>&1 && echo matlab -batch || echo octave --no-gui --quiet --eval) " + statement;
    });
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
