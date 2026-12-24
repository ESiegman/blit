// A build in a clean environment (cleanenv.hpp).
#include "cleanenv.hpp"

#include <algorithm>
#include <cctype>

#include "missing.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// What every program expects to be told, and the ways out of the machine.
constexpr const char* kKept[] = {"HOME", "USER", "LOGNAME", "TERM", "COLORTERM", "LANG", "LC_ALL", "LC_CTYPE", "TZ", "TMPDIR", "SSH_AUTH_SOCK", "http_proxy", "https_proxy", "no_proxy", "all_proxy",
                                 "HTTP_PROXY", "HTTPS_PROXY", "NO_PROXY", "ALL_PROXY", "SSL_CERT_FILE", "SSL_CERT_DIR", "CURL_CA_BUNDLE", "NIX_SSL_CERT_FILE"};

// Variables compilers, linkers and build tools read by themselves, so that
// no file of the project's names them; what each does.
constexpr struct {
    const char *name, *does;
} kRead[] = {
    {"CC", "names the C compiler"},
    {"CXX", "names the C++ compiler"},
    {"LD", "names the linker"},
    {"CFLAGS", "adds options to the C compiler's"},
    {"CXXFLAGS", "adds options to the C++ compiler's"},
    {"CPPFLAGS", "adds options to the preprocessor's"},
    {"LDFLAGS", "adds options to the linker's"},
    {"CPATH", "adds folders of headers"},
    {"C_INCLUDE_PATH", "adds folders of C headers"},
    {"CPLUS_INCLUDE_PATH", "adds folders of C++ headers"},
    {"LIBRARY_PATH", "adds folders of libraries"},
    {"LD_LIBRARY_PATH", "adds folders of shared libraries"},
    {"DYLD_LIBRARY_PATH", "adds folders of shared libraries"},
    {"PKG_CONFIG_PATH", "adds folders of pkg-config's files"},
    {"CMAKE_PREFIX_PATH", "adds folders CMake finds packages in"},
    {"CMAKE_TOOLCHAIN_FILE", "names CMake's toolchain file"},
    {"CMAKE_GENERATOR", "chooses CMake's generator"},
    {"MAKEFLAGS", "adds options to make's"},
    {"SDKROOT", "names the SDK"},
    {"PYTHONPATH", "adds folders of Python modules"},
    {"VIRTUAL_ENV", "names a Python environment"},
    {"CONDA_PREFIX", "names a conda environment"},
    {"NODE_PATH", "adds folders of Node modules"},
    {"RUSTFLAGS", "adds options to rustc's"},
    {"CARGO_BUILD_TARGET", "chooses Cargo's target"},
    {"GOFLAGS", "adds options to go's"},
    {"JAVA_HOME", "names the Java installation"},
    {"TCLLIBPATH", "adds folders of Tcl packages"},
};

// The shell's, the terminal's and the desktop's own: no build's.
constexpr const char* kNoise[] = {"PATH", "PWD", "OLDPWD", "SHLVL", "SHELL", "_", "EDITOR", "VISUAL", "PAGER", "LESS", "LS_COLORS", "LSCOLORS", "PS1", "DISPLAY", "WAYLAND_DISPLAY", "HOSTNAME", "HOST", "MAIL",
                                  "MANPATH", "INFOPATH", "HISTFILE", "HISTSIZE", "TERM_PROGRAM", "TERM_PROGRAM_VERSION", "TERM_SESSION_ID", "DBUS_SESSION_BUS_ADDRESS", "NAME"};
constexpr std::string_view kNoiseStarts[] = {"BLIT_", "XDG_", "LC_", "GNOME_", "KDE_", "ZSH", "BASH", "__", "SSH_", "LESS"};

bool is_name(std::string_view n) {
    return !n.empty() && !std::isdigit(static_cast<unsigned char>(n[0])) && std::ranges::all_of(n, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

std::string names_line(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& n : names)
        if (is_name(n)) out += (out.empty() ? "" : " ") + n;
    return out;
}

// $1 the project, $2 the copy's folder, $3 the task, $4 the variables kept,
// $5 folders for the PATH, $6 the variables a failure may be of; then the
// project's own variables.
//
// With git, the copy is a clone that shares the project's objects (so that
// `git describe` works in it) with the working files over it: those git
// tracks as they are now, and those it neither tracks nor ignores. What an
// earlier build left among the latter (nothing says that git is to ignore
// it) must not be taken for built: object files and configured build
// folders are left out, and git's own files are made newer than the rest.
constexpr const char* kScript = R"sh(root=$1 copy=$2 task=$3 keep=$4 more=$5 left=$6
shift 6
umask 077
mkdir "$copy" || exit 1
trap 'cd /; rm -rf "$copy"' EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
cd "$root" || exit 1
top=$(git rev-parse --show-toplevel 2>/dev/null)
if [ -n "$top" ]; then
  sub=$(git rev-parse --show-prefix)
  to=$copy/w
  [ -z "$sub" ] || to=$copy/top
  git clone -q --shared --no-checkout "$top" "$to" >/dev/null 2>&1 && git -C "$to" reset -q >/dev/null 2>&1
  mkdir -p "$to"
  (cd "$top" && git ls-files -z -c -o --exclude-standard -x '*.o' -x '*.obj' -x '*.a' -x '*.so' -x '*.dylib' | tar --null -T - -cf - 2>/dev/null) | (cd "$to" && tar -xf - 2>/dev/null)
  (cd "$to" && git ls-files -z 2>/dev/null | xargs -0 touch -c 2>/dev/null)
  [ -z "$sub" ] || { mkdir -p "$to/$sub"; ln -s "top/${sub%/}" "$copy/w"; }
  new=$(git ls-files -o --exclude-standard | wc -l | tr -d ' ')
  what="a copy without what git ignores"
  case $new in 0) ;; 1) what="$what (1 file in it is not in git yet)" ;; *) what="$what ($new files in it are not in git yet)" ;; esac
else
  mkdir "$copy/w"
  tar -cf - --exclude ./build --exclude './build-*' --exclude './cmake-build-*' --exclude ./builddir --exclude ./out --exclude ./target --exclude node_modules --exclude .venv --exclude .pixi --exclude __pycache__ --exclude '*.o' --exclude '*.a' . 2>/dev/null | (cd "$copy/w" && tar -xf - 2>/dev/null)
  (cd "$copy/w" && find . -type f ! -perm -100 -exec touch {} + 2>/dev/null)
  what="a copy without its build folders (there is no git here to say what is ignored)"
fi
cd "$copy/w" || exit 1
for f in */CMakeCache.txt */*/CMakeCache.txt; do [ -f "$f" ] && rm -rf "${f%/CMakeCache.txt}"; done
for f in */meson-private */*/meson-private; do [ -d "$f" ] && rm -rf "${f%/meson-private}"; done
base=
[ -x /usr/libexec/path_helper ] && base=$(PATH=; eval "$(/usr/libexec/path_helper -s)"; printf %s "$PATH")
[ -n "$base" ] || base=$(getconf PATH 2>/dev/null || echo /usr/bin:/bin)
for d in /usr/local/bin /opt/homebrew/bin /usr/sbin /sbin; do
  case ":$base:" in *":$d:"*) ;; *) [ -d "$d" ] && base=$base:$d ;; esac
done
path=${more:+$more:}$base
for n in $keep; do
  eval "s=\${$n+x} v=\${$n-}"
  [ -z "$s" ] || set -- "$n=$v" "$@"
done
printf '[clean environment: %s; PATH is %s]\n' "$what" "$path"
env -i SHELL=/bin/sh "$@" PATH="$path" PWD="$copy/w" /bin/sh -c "$task"
status=$?
if [ $status -ne 0 ] && [ -n "$left" ]; then
  set -f
  any=$(printf %s "$left" | tr ' ' '|')
  grep -rnoIwE --exclude-dir=.git -e "$any" . 2>/dev/null | awk -F: '!had[$3]++ && NF == 3 { sub(/^\.\//, "", $1); printf "[%s is set in your shell, not here: %s:%s names it]\n", $3, $1, $2 }' | head -n 8
fi
exit $status
)sh";

}  // namespace

std::string clean_folder(const std::string& copy) { return copy + "/w"; }

std::string clean_command(const CleanRun& r) {
    std::vector<std::string> keep(std::begin(kKept), std::end(kKept));
    keep.insert(keep.end(), r.keep.begin(), r.keep.end());
    std::string path;
    for (const std::string& d : r.path) path += (path.empty() ? "" : ":") + d;
    std::vector<std::string> words = {"/bin/sh", "-c", kScript, "blit-clean", r.root, r.copy, r.task, names_line(keep), path, names_line(r.left)};
    for (const std::string& v : r.vars)
        if (const size_t eq = v.find('='); eq != std::string::npos && is_name(std::string_view(v).substr(0, eq)) && !v.starts_with("PATH=")) words.push_back(v);
    return sh_join(words);
}

std::vector<std::string> clean_left_out(const std::vector<std::string>& shell, const CleanRun& r) {
    std::vector<std::string> out;
    for (const std::string& e : shell) {
        const std::string name = e.substr(0, e.find('='));
        const auto is = [&](std::string_view o) { return name == o; };
        if (!is_name(name) || name.size() < 2 || std::ranges::any_of(kKept, is) || std::ranges::any_of(kNoise, is) || std::ranges::any_of(r.keep, is)) continue;
        if (std::ranges::any_of(kNoiseStarts, [&](std::string_view s) { return name.starts_with(s); })) continue;
        if (std::ranges::any_of(r.vars, [&](const std::string& v) { return v.starts_with(name + "="); })) continue;
        out.push_back(name);
    }
    std::ranges::sort(out);
    return out;
}

std::vector<std::string> clean_findings(std::string_view output, const std::vector<std::string>& left, const CleanLook& look) {
    std::vector<std::string> out, maybe;
    std::vector<std::string> asked, told;
    const auto program = [&](std::string name) {
        if (name.empty() || name.contains('/') || std::ranges::find(asked, name) != asked.end()) return;
        asked.push_back(name);
        if (const std::string dir = look.where(name); !dir.empty()) out.push_back(name + " is in " + dir + ", which only your shell puts on the PATH");
    };
    const bool git = !output.contains("(there is no git here");
    const auto file = [&](std::string_view name) {  // ('x', `x', "x": as each tool writes it)
        constexpr std::string_view kQuotes = "'\"`";
        while (!name.empty() && kQuotes.contains(name.front())) name.remove_prefix(1);
        while (!name.empty() && (kQuotes.contains(name.back()) || name.back() == '.' || name.back() == ',')) name.remove_suffix(1);
        if (name.starts_with("./")) name.remove_prefix(2);
        std::string f(name);
        if (f.empty() || std::ranges::find(asked, f) != asked.end() || !look.has(f)) return;
        out.push_back(f + (git ? " is in your project, but git ignores it" : " is in your project, but left out of the copy as built"));
        asked.push_back(std::move(f));
    };
    for (std::string_view l : str_split(output, '\n')) {
        l = str_trim(l);
        if (l.starts_with('[') && l.contains(" is set in your shell, not here")) {
            const std::string name(l.substr(1, l.find(' ') - 1));
            told.push_back(name);
            std::string say = name + " is set only in your shell";
            for (const auto& k : kRead)
                if (name == k.name) say += " (it " + std::string(k.does) + ")";
            const size_t at = l.find("here: "), end = l.rfind(" names it]");
            if (at != std::string_view::npos && end != std::string_view::npos && end > at) say += ", and " + std::string(l.substr(at + 6, end - at - 6)) + " names it";
            maybe.push_back(std::move(say));
            continue;
        }
        program(shell_not_found(l));
        // A file: "cat: x: No such file or directory", "a.c:1:10: fatal
        // error: x.h: No such file", Python's "...: 'x'", make's "No rule".
        if (const size_t at = l.find("No such file"); at != std::string_view::npos) {
            const std::string_view after = l.substr(at);
            const size_t colon = after.find(": ");
            const std::string_view before = str_trim(l.substr(0, at), " \t:");
            file(colon != std::string_view::npos ? str_trim(after.substr(colon + 2)) : before.substr(before.find_last_of(" \t") + 1));
        }
        if (constexpr std::string_view kRule = "No rule to make target "; l.contains(kRule)) {
            const std::string_view rest = l.substr(l.find(kRule) + kRule.size());
            file(rest.substr(0, rest.find_first_of(" ,", 1)));
        }
        // make's own word for it, and CMake's.
        if (l.starts_with("make") && l.ends_with(": No such file or directory")) {
            const std::string_view rest = l.substr(l.find(':') + 1);
            program(std::string(str_trim(rest.substr(0, rest.rfind(": No such")))));
        }
        for (const std::string_view s : {" is not a full path and was not found in the PATH", " not found in PATH"})
            if (const size_t at = l.find(s); at != std::string_view::npos) {
                const std::string_view before = str_trim(l.substr(0, at));
                program(std::string(before.substr(before.find_last_of(" \t:'\"`") + 1)));
            }
    }
    for (const auto& k : kRead)
        if (std::ranges::find(left, k.name) != left.end() && std::ranges::find(told, k.name) == told.end()) maybe.push_back(std::string(k.name) + " is set only in your shell (it " + k.does + ")");
    return out.empty() ? maybe : out;
}

}  // namespace blit
