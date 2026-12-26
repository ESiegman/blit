#include "archmodel.hpp"
#include "archcycles.hpp"
#include "strutil.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <regex>
#include <set>

#include "finder.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "treehost.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

std::string ext_of(std::string_view p) {
    const size_t dot = p.find_last_of('.'), slash = p.find_last_of('/');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) return {};
    std::string e(p.substr(dot + 1));
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

enum Lang { kNone, kC, kPy, kM, kHdl, kOther };  // (kOther: arch_files' every_language only, read by other_imports)

Lang lang_of(std::string_view p) {
    const std::string e = ext_of(p);
    if (e == "c" || e == "h" || e == "cc" || e == "cpp" || e == "cxx" || e == "hpp" || e == "hh" || e == "hxx" || e == "inl" || e == "cu" || e == "hip" || e == "ino" || e == "cppm" || e == "ixx" || e == "mpp" || e == "cxxm" || e == "ccm") return kC;
    if (e == "py") return kPy;
    if (e == "m") return kM;
    if (e == "v" || e == "sv" || e == "svh" || e == "vh") return kHdl;
    static const std::set<std::string> other = {"rs", "go", "js", "jsx", "mjs", "cjs", "ts", "tsx", "mts", "cts", "vue", "svelte", "java", "kt", "kts", "scala",
                                                "rb", "lua", "zig", "hs", "jl", "dart", "php"};
    if (other.contains(e)) return kOther;
    return kNone;
}

// The files a file of one of the other languages imports, as they say them
// (resolved by other_resolve): each what it says and where.
struct Said {
    std::string what;  // "./draw", "crate::body", "orbits/physics", "a.b.C", "mod:body" (Rust's mod body;), "rel:x.zig" (beside it)
    size_t off = 0;
};
std::vector<Said> other_imports(const std::string& path, const std::string& t) {
    std::vector<Said> out;
    const std::string e = ext_of(path);
    // What `pattern` gives (its first group that matched) at each of `words`
    // where one may stand: a word's start, a line's first word, or its first
    // column. The pattern is matched against the little that follows, never
    // the whole file: std::regex recurses once per character a repeat takes,
    // and a long run of blanks (or a quote that is not closed) would overflow
    // the stack.
    enum Place : u8 { kWord, kLine, kColumn };
    constexpr size_t kLongest = 512;
    auto each = [&](Place place, std::initializer_list<std::string_view> words, const char* pattern, const char* prefix = "") {
        const std::regex re(pattern);
        for (size_t at = 0; at < t.size(); ++at) {
            if (at > 0 && (word_char(t[at - 1]) || (place == kColumn && t[at - 1] != '\n'))) continue;
            if (std::ranges::none_of(words, [&](std::string_view w) { return std::string_view(t).substr(at).starts_with(w); })) continue;
            if (place == kLine) {
                const size_t before = std::string_view(t).substr(0, at).find_last_not_of(" \t\r\f\v");
                if (before != std::string_view::npos && t[before] != '\n') continue;
            }
            const char* const from = t.data() + at;
            std::cmatch m;
            if (!std::regex_search(from, from + std::min(kLongest, t.size() - at), m, re, std::regex_constants::match_continuous)) continue;
            for (size_t g = 1; g < m.size(); ++g)
                if (m[g].matched) {
                    out.push_back({prefix + m[g].str(), at});
                    break;
                }
            at += static_cast<size_t>(m.length(0)) - 1;
        }
    };
    if (e == "rs") {
        each(kLine, {"pub", "mod"}, R"x((?:pub(?:\([^)]*\))?\s+)?mod\s+(\w+)\s*;)x", "mod:");
        each(kLine, {"pub", "use"}, R"x((?:pub(?:\([^)]*\))?\s+)?use\s+((?:crate|self|super)(?:::\w+)+))x");
    } else if (e == "go") {
        each(kWord, {"import"}, R"x(import\s+(?:\w+\s+)?"([^"]+)")x");
        const size_t block = t.find("import (");
        if (block != std::string::npos) {
            const size_t close = std::min(t.find(')', block), t.size());
            for (size_t open = t.find('"', block); open < close;) {
                const size_t end = t.find('"', open + 1);
                if (end >= close) break;
                if (end > open + 1) out.push_back({t.substr(open + 1, end - open - 1), open});
                open = t.find('"', end + 1);
            }
        }
    } else if (e == "js" || e == "jsx" || e == "mjs" || e == "cjs" || e == "ts" || e == "tsx" || e == "mts" || e == "cts" || e == "vue" || e == "svelte") {
        each(kWord, {"from", "import", "require"}, R"x(from\s+['"]([^'"]+)['"]|import\s+['"]([^'"]+)['"]|require\(\s*['"]([^'"]+)['"]\s*\)|import\(\s*['"]([^'"]+)['"]\s*\))x");
    } else if (e == "java" || e == "kt" || e == "kts" || e == "scala") {
        each(kLine, {"import"}, R"x(import\s+(?:static\s+)?([\w.]+))x");
    } else if (e == "rb") {
        each(kWord, {"require_relative"}, R"x(require_relative\s*\(?\s*['"]([^'"]+)['"])x", "rel:");
        each(kWord, {"require"}, R"x(require\s*\(?\s*['"]([^'"]+)['"])x");
    } else if (e == "lua") {
        each(kWord, {"require"}, R"x(require\s*\(?\s*['"]([^'"]+)['"])x");
    } else if (e == "zig") {
        each(kWord, {"@import"}, R"x(@import\(\s*"([^"]+\.zig)"\s*\))x", "rel:");
    } else if (e == "hs") {
        each(kColumn, {"import"}, R"x(import\s+(?:qualified\s+)?([A-Z][\w.]*))x");
    } else if (e == "jl") {
        each(kWord, {"include"}, R"x(include\(\s*"([^"]+)"\s*\))x", "rel:");
    } else if (e == "dart") {
        each(kWord, {"import", "export", "part"}, R"x((?:import|export|part)\s+'([^']+)')x");
    } else if (e == "php") {
        each(kWord, {"require", "include"}, R"x((?:require|include)(?:_once)?\s*\(?\s*['"]([^'"]+)['"])x", "rel:");
        each(kLine, {"use"}, R"x(use\s+([\w\\]+))x");
    }
    return out;
}

std::string dir_of(const std::string& p) { return std::string(path_dir(p)); }

std::string stem_of(const std::string& p) {
    const size_t s = p.rfind('/');
    std::string n = s == std::string::npos ? p : p.substr(s + 1);
    return n.substr(0, n.rfind('.'));
}

// "a/./b/../c" as "a/c".
std::string normal(const std::string& p) {
    std::vector<std::string> parts;
    for (size_t at = 0; at <= p.size();) {
        size_t e = p.find('/', at);
        if (e == std::string::npos) e = p.size();
        const std::string part = p.substr(at, e - at);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        at = e + 1;
    }
    std::string out;
    for (const std::string& s : parts) out += (out.empty() ? "" : "/") + s;
    return out;
}

// The text with comments blanked (C's and SystemVerilog's // and /* */, Python's and MATLAB's # and %),
// and what is inside C++'s raw strings and Python's long ones (code written there is not the file's).
std::string uncommented(std::string_view s, Lang l) {
    std::string out(s);
    auto blank = [&](size_t from, size_t to) {
        for (size_t k = from; k < to && k < out.size(); ++k)
            if (out[k] != '\n') out[k] = ' ';
    };
    for (size_t i = 0; i < out.size(); ++i) {
        const char c = out[i];
        if (l == kC && c == '"' && i > 0 && out[i - 1] == 'R' && (i < 2 || !word_char(out[i - 2]) || out[i - 2] == 'L' || out[i - 2] == 'u' || out[i - 2] == 'U' || out[i - 2] == '8')) {
            const size_t open = out.find('(', i);
            if (open != std::string::npos && open - i <= 17) {
                const std::string end = ")" + out.substr(i + 1, open - i - 1) + "\"";
                const size_t close = std::min(out.find(end, open), out.size());
                blank(open + 1, close);
                i = std::min(close + end.size(), out.size()) - 1;
                continue;
            }
        }
        if (l == kPy && (c == '"' || c == '\'')) {
            const std::string three(3, c);
            if (out.compare(i, 3, three) == 0) {
                const size_t close = std::min(out.find(three, i + 3), out.size());
                blank(i + 3, close);
                i = std::min(close + 3, out.size()) - 1;
                continue;
            }
        }
        if (l == kC && c == '\'' && i + 2 < out.size() && (i == 0 || !word_char(out[i - 1]) || out[i - 1] == 'L' || out[i - 1] == 'u' || out[i - 1] == 'U')) {  // ('"', '\\'': not a digit's separator)
            const size_t close = out.find('\'', i + (out[i + 1] == '\\' ? 3 : 2));
            if (close != std::string::npos && close - i < 12) i = close;
            continue;
        }
        if (l == kM && (c == '"' || c == '\'')) {
            // MATLAB's "..." and '...' (a quote in one is written twice): a %
            // there is text. After a value, a ' transposes it.
            const char before = i > 0 ? out[i - 1] : '\n';
            if (c == '\'' && (word_char(before) || before == ')' || before == ']' || before == '}' || before == '.' || before == '\'' || before == '"')) continue;
            for (++i; i < out.size() && out[i] != '\n'; ++i)
                if (out[i] == c) {
                    if (i + 1 >= out.size() || out[i + 1] != c) break;
                    ++i;
                }
            continue;
        }
        if (c == '"' || (c == '\'' && l == kPy)) {  // (a string: kept, it may be an #include's)
            for (++i; i < out.size() && out[i] != c && out[i] != '\n'; ++i)
                if (out[i] == '\\') ++i;
            continue;
        }
        if ((l == kC || l == kHdl) && out.compare(i, 2, "//") == 0) {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        } else if ((l == kC || l == kHdl) && out.compare(i, 2, "/*") == 0) {
            for (; i < out.size() && out.compare(i, 2, "*/") != 0; ++i)
                if (out[i] != '\n') out[i] = ' ';
            if (i + 1 < out.size()) out[i] = out[i + 1] = ' ', ++i;
        } else if ((l == kPy && c == '#') || (l == kM && c == '%')) {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        }
    }
    return out;
}

// C's and POSIX's headers with an ending: <time.h> is never the project's own time.h.
bool c_header(const std::string& name) {
    static const std::set<std::string> k = {"assert.h", "complex.h", "ctype.h", "errno.h", "fenv.h", "float.h", "inttypes.h", "iso646.h", "limits.h", "locale.h", "math.h", "setjmp.h",
                                            "signal.h", "stdalign.h", "stdarg.h", "stdatomic.h", "stdbit.h", "stdbool.h", "stdckdint.h", "stddef.h", "stdint.h", "stdio.h", "stdlib.h",
                                            "stdnoreturn.h", "string.h", "strings.h", "tgmath.h", "threads.h", "time.h", "uchar.h", "wchar.h", "wctype.h", "unistd.h", "fcntl.h",
                                            "pthread.h", "sched.h", "semaphore.h", "poll.h", "dirent.h", "dlfcn.h", "malloc.h", "memory.h", "regex.h", "glob.h", "getopt.h", "termios.h",
                                            "netdb.h", "pwd.h", "grp.h", "spawn.h", "syslog.h", "utime.h", "wordexp.h", "elf.h", "link.h", "endian.h", "windows.h"};
    return k.contains(name);
}

// Python's own modules that a project's file may share a name with.
bool py_own(const std::string& name) {
    static const std::set<std::string> k = {
        "abc", "argparse", "array", "ast", "asyncio", "atexit", "base64", "binascii", "bisect", "builtins", "bz2", "calendar", "cmath", "cmd", "code", "codecs", "collections", "colorsys",
        "concurrent", "configparser", "contextlib", "copy", "csv", "ctypes", "curses", "dataclasses", "datetime", "decimal", "difflib", "dis", "email", "encodings", "enum", "errno",
        "filecmp", "fnmatch", "fractions", "ftplib", "functools", "gc", "getpass", "gettext", "glob", "graphlib", "gzip", "hashlib", "heapq", "hmac", "html", "http", "imaplib", "importlib",
        "inspect", "io", "ipaddress", "itertools", "json", "keyword", "linecache", "locale", "logging", "lzma", "mailbox", "marshal", "math", "mimetypes", "mmap", "multiprocessing",
        "numbers", "operator", "os", "pathlib", "pdb", "pickle", "pkgutil", "platform", "plistlib", "pprint", "profile", "pty", "queue", "random", "re", "readline", "reprlib", "resource",
        "runpy", "sched", "secrets", "select", "selectors", "shelve", "shlex", "shutil", "signal", "site", "smtplib", "socket", "socketserver", "sqlite3", "ssl", "stat", "statistics",
        "string", "stringprep", "struct", "subprocess", "symtable", "sys", "sysconfig", "syslog", "tarfile", "tempfile", "termios", "textwrap", "threading", "time", "timeit", "tkinter",
        "token", "tokenize", "tomllib", "trace", "traceback", "tracemalloc", "tty", "turtle", "types", "typing", "unicodedata", "unittest", "urllib", "uuid", "venv", "warnings", "wave",
        "weakref", "webbrowser", "winreg", "wsgiref", "xml", "xmlrpc", "zipfile", "zipimport", "zlib", "zoneinfo"};
    return k.contains(name);
}

u32 line_at(std::string_view s, size_t off) { return static_cast<u32>(std::count(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(std::min(off, s.size())), '\n') + 1); }

std::string line_text(std::string_view s, size_t off) {
    const size_t a = s.rfind('\n', off == 0 ? 0 : off - 1);
    const size_t from = a == std::string_view::npos || off == 0 ? 0 : a + 1;
    const size_t e = s.find('\n', off);
    return trim(s.substr(from, e == std::string_view::npos ? std::string_view::npos : e - from));
}

// The folders not gone into: those of these names, those whose name starts
// or ends so.
constexpr std::string_view kSkippedDirs[] = {"node_modules", "__pycache__", "venv", "dist", "out", "obj_dir", "target"};
constexpr std::string_view kSkippedStarts[] = {".", "build", "cmake-build"};
constexpr std::string_view kSkippedEnd = ".app";

}  // namespace

bool arch_skips(const std::string& n) {
    return std::ranges::find(kSkippedDirs, n) != std::end(kSkippedDirs) || std::ranges::any_of(kSkippedStarts, [&](std::string_view s) { return n.starts_with(s); }) || n.ends_with(kSkippedEnd);
}

namespace {

// find's words for the folders not gone into.
std::string skipped_names() {
    std::string out;
    auto name = [&](const std::string& glob) { out += (out.empty() ? "-name " : " -o -name ") + sh_word(glob); };
    for (const std::string_view d : kSkippedDirs) name(std::string(d));
    for (const std::string_view s : kSkippedStarts) name(std::string(s) + "?*");  // (not "." itself, where it starts)
    name("build");
    name("*" + std::string(kSkippedEnd));
    return out;
}

// The links to folders met on a walk, and which of them lead somewhere the
// walk does not go anyway: one back up the tree would be gone round and
// round, one to a folder beside it read twice.
class FolderLinks {
public:
    explicit FolderLinks(const std::string& root) : far_(is_remote(root)) {
        if (std::string host, there; far_) {
            if (tree_address(root) || !split_remote(root, &host, &there)) return;
            ask(root);
        } else if (char* real = ::realpath(root.c_str(), nullptr)) {
            real_ = real;
            std::free(real);
        }
        if (!real_.empty()) gone_.push_back(real_);
    }
    // Where the walk's root really is ("": not known, and every link is followed).
    const std::string& root() const { return real_; }
    // The folder `path` (its parent really at `parent`): whether to go in, and where it really is.
    bool enter(const std::string& path, const std::string& parent, const std::string& name, std::string* real) {
        real->clear();
        if (parent.empty()) return true;
        *real = (parent == "/" ? "" : parent) + "/" + name;
        std::string to;
        if (far_) {
            if (const auto it = links_.find(*real); it != links_.end()) to = it->second;
        } else if (struct stat st{}; ::lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) {
            if (char* at = ::realpath(path.c_str(), nullptr)) {
                to = at;
                std::free(at);
            }
        }
        if (to.empty()) return std::ranges::find(gone_, *real) == gone_.end();  // (a folder: unless a link led to it before)
        if (std::ranges::any_of(gone_, [&](const std::string& g) { return reached(to, g); })) return false;
        *real = to;
        gone_.push_back(to);
        if (far_) ask(path);  // (its own links)
        return true;
    }

private:
    bool far_;
    std::string real_;
    std::vector<std::string> gone_;             // (the root, and where each link followed led)
    std::map<std::string, std::string> links_;  // (another machine's: where each link to a folder is, and leads)

    // Whether the walk of `from` comes to `to`: it is in it, and in no folder left out.
    static bool reached(const std::string& to, const std::string& from) {
        if (to == from) return true;
        const std::string in = from == "/" ? from : from + "/";
        if (!to.starts_with(in)) return false;
        for (size_t at = in.size(); at < to.size();) {
            const size_t end = std::min(to.find('/', at), to.size());
            if (arch_skips(to.substr(at, end - at))) return false;
            at = end + 1;
        }
        return true;
    }
    // Another machine's links under a folder, in one question: a line of where it is and one of where it leads, each.
    void ask(const std::string& dir) {
        std::string out;
        const std::string each = "for l; do to=$(cd \"$l\" 2>/dev/null && pwd -P) && at=$(cd \"${l%/*}\" && pwd -P) && printf '%s/%s\\n%s\\n' \"${at%/}\" \"${l##*/}\" \"$to\"; done";
        if (!fs_run(dir, "pwd -P; find . -type d \\( " + skipped_names() + " \\) -prune -o -type l -exec sh -c " + sh_word(each) + " sh {} +; true", &out, 20'000)) return;
        std::vector<std::string> lines;
        for (size_t at = 0; at < out.size();) {
            const size_t nl = std::min(out.find('\n', at), out.size());
            lines.push_back(out.substr(at, nl - at));
            at = nl + 1;
        }
        if (lines.empty()) return;
        if (real_.empty()) real_ = lines[0];
        for (size_t k = 1; k + 1 < lines.size(); k += 2) links_[lines[k]] = lines[k + 1];
    }
};

// Each file `wanted` under root, in the order of their paths, till `take` says no more.
void walk_files(const std::string& root, const std::function<bool(const std::string&)>& skip, const std::function<bool(std::string_view)>& wanted, const std::function<bool(const std::string&)>& take) {
    bool more = true;
    FolderLinks links(root);
    std::function<void(const std::string&, const std::string&)> walk = [&](const std::string& rel, const std::string& at) {
        std::vector<FsEntry> es = fs_list(rel.empty() ? root : root + "/" + rel);
        std::ranges::sort(es, [](const FsEntry& a, const FsEntry& b) { return a.name < b.name; });
        for (const FsEntry& e : es) {
            if (!more) return;
            const std::string p = rel.empty() ? e.name : rel + "/" + e.name;
            if (e.dir ? arch_skips(e.name) : !wanted(p)) continue;
            if (skip && skip(p)) continue;
            if (std::string real; !e.dir) more = take(p);
            else if (links.enter(root + "/" + p, at, e.name, &real)) walk(p, real);
        }
    };
    walk({}, links.root());
}

}  // namespace

std::string arch_search_command(const std::vector<std::string_view>& extensions, std::string_view pattern) {
    const std::string dirs = skipped_names();
    std::string files;
    for (const std::string_view e : extensions) files += (files.empty() ? "-name " : " -o -name ") + sh_word("*." + std::string(e));
    // (find gives grep's "no such line" on as a failure of its own: only a
    // program that could not be started at all is one here.)
    const std::string look = "find . -type d \\( " + dirs + " \\) -prune -o -type f \\( " + files + " \\) -exec grep -lE -e " + sh_word(pattern) + " {} +; [ $? -lt 126 ]";
    return "sh -c " + sh_word(look);  // (whatever shell the machine's user has)
}

bool arch_source(std::string_view path) {
    const Lang l = lang_of(path);
    return l != kNone && l != kOther;
}

std::string arch_uncommented(const std::string& path, std::string_view text) { return uncommented(text, lang_of(path)); }

static std::vector<ArchFile> read_files(const std::string& root, size_t most, const std::function<bool(const std::string&)>& skip, const std::function<bool(std::string_view)>& wanted,
                                        const std::stop_token& stop) {
    std::vector<ArchFile> out;
    if (!most) return out;
    walk_files(root, skip, wanted, [&](const std::string& p) {
        if (stop.stop_requested()) return false;
        ArchFile f;
        f.path = p;
        if (!fs_read(root + "/" + p, &f.text, 1u << 20)) return true;
        f.lines = static_cast<u32>(std::count(f.text.begin(), f.text.end(), '\n') + (f.text.empty() || f.text.back() == '\n' ? 0 : 1));
        out.push_back(std::move(f));
        return out.size() < most;
    });
    return out;
}

std::vector<ArchFile> arch_files(const std::string& root, size_t most, bool every_language, const std::function<bool(const std::string&)>& skip) {
    return read_files(root, most, skip, [&](std::string_view p) { return every_language ? lang_of(p) != kNone : arch_source(p); }, {});
}

std::vector<ArchFile> arch_python_files(const std::string& root, const std::stop_token& stop, size_t most) {
    return read_files(root, most, {}, [](std::string_view p) { return p.ends_with(".py"); }, stop);
}

std::vector<std::pair<std::string, u64>> arch_paths(const std::string& root, size_t most, const std::function<bool(const std::string&)>& skip) {
    std::vector<std::pair<std::string, u64>> out;
    if (!most) return out;
    walk_files(root, skip, arch_source, [&](const std::string& p) {
        std::error_code bad;
        const std::filesystem::path full(root + "/" + p);
        const i64 when = file_stamp(full.string());
        if (!when) return true;
        const auto size = std::filesystem::file_size(full, bad);
        if (bad || size > (1u << 20)) return true;
        out.emplace_back(p, static_cast<u64>(when) * 31 + size);
        return out.size() < most;
    });
    return out;
}

ArchFacts arch_facts(const std::string& path, const std::string& text) {
    ArchFacts f;
    const Lang l = lang_of(path);
    if (l == kC && (text.find("module") != std::string::npos || text.find("import") != std::string::npos)) {
        const CxxUnit u = cxx_module_unit(text);
        f.unit = u.module, f.exported = u.exported;
    } else if (l == kHdl) {
        const std::string t = uncommented(text, kHdl);
        for (size_t at = t.find("module"); at != std::string::npos; at = t.find("module", at + 6)) {
            if ((at > 0 && word_char(t[at - 1])) || (at + 6 < t.size() && word_char(t[at + 6]))) continue;
            size_t i = at + 6;
            while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
            size_t j = i;
            while (j < t.size() && word_char(t[j])) ++j;
            if (j > i) f.modules.push_back(t.substr(i, j - i));
        }
    }
    return f;
}

void ArchResolver::add(const std::string& path, const ArchFacts& facts) {
    all_.insert(path);
    by_name_[path.substr(path.rfind('/') + 1)].push_back(path);
    by_dir_[dir_of(path)].push_back(path);
    const Lang l = lang_of(path);
    if (!facts.unit.empty()) {
        CxxUnit u;
        u.path = path, u.module = facts.unit, u.exported = facts.exported;
        units_.push_back(std::move(u));
    }
    if (l == kPy) {
        // (a.b as a/b.py or a/b/__init__.py, from the root or from a folder under it: src/pkg/mod.py is pkg.mod too)
        std::string m = path.substr(0, path.size() - 3);
        if (m.ends_with("/__init__")) m.resize(m.size() - 9);
        for (char& c : m)
            if (c == '/') c = '.';
        modules_[m].push_back({"", path});
        for (size_t d = m.find('.'); d != std::string::npos; d = m.find('.', d + 1)) modules_[m.substr(d + 1)].push_back({path.substr(0, d), path});
    } else if (l == kM) {
        m_funcs_.emplace(stem_of(path), path);
    }
    for (const std::string& m : facts.modules) hdl_mods_.emplace(m, path);
}

// An #include's file: beside it, else the one whose path ends in what it
// says (of several, the one that shares the most folders with the file).
std::string ArchResolver::include(const std::string& from, const std::string& said, bool angled) const {
    const std::string beside = normal((dir_of(from).empty() ? "" : dir_of(from) + "/") + said);
    if (!angled && all_.contains(beside)) return beside;
    if (angled && c_header(said)) return {};  // (<string.h> is the system's, whatever the project has by that name)
    if (all_.contains(normal(said))) return normal(said);
    if (all_.contains(beside)) return beside;
    const auto it = by_name_.find(said.substr(said.rfind('/') + 1));
    if (it == by_name_.end()) return {};
    std::string best;
    size_t most = 0;
    for (const std::string& p : it->second) {
        if (p != said && !p.ends_with("/" + said)) continue;
        size_t same = 0;
        for (size_t i = 0; i < p.size() && i < from.size() && p[i] == from[i]; ++i)
            if (p[i] == '/') ++same;
        if (best.empty() || same > most) best = p, most = same;
    }
    return best;
}

// A Python module's file: under the root, else under the importing file's
// folder or the nearest folder above it, else under any other (a tests/
// beside src/). A name of Python's own (json, logging) is the project's
// only under the root, and a relative import's names all start there.
std::string ArchResolver::py_module(const std::string& from, const std::string& name, bool relative) const {
    const auto it = modules_.find(name);
    if (it == modules_.end()) return {};
    for (const PyPlace& p : it->second)
        if (p.under.empty()) return p.path;
    if (relative || py_own(name.substr(0, name.find('.')))) return {};
    const PyPlace* best = &it->second.front();
    size_t near = 0;
    for (const PyPlace& p : it->second)
        if (from.starts_with(p.under + "/") && p.under.size() > near) best = &p, near = p.under.size();
    return best->path;
}

// The one file whose path ends in this.
std::string ArchResolver::ends_in(const std::string& tail) const {
    const auto it = by_name_.find(tail.substr(tail.rfind('/') + 1));
    if (it == by_name_.end()) return {};
    for (const std::string& p : it->second)
        if (p == tail || p.ends_with("/" + tail)) return p;
    return {};
}

// (The other languages': what an import says, as a file of the project.
// A path beside the file with the language's endings tried; a dotted or
// slashed name as the file whose path ends in it; Go's package as the
// first file of the folder whose path ends in it.)
std::string ArchResolver::other(const std::string& from, const std::string& said) const {
    const std::string e = ext_of(from), here = dir_of(from);
    auto beside = [&](const std::string& rel, std::initializer_list<const char*> endings) -> std::string {
        const std::string base = normal((here.empty() ? "" : here + "/") + rel);
        if (all_.contains(base)) return base;
        for (const char* x : endings)
            if (all_.contains(base + x)) return base + x;
        return {};
    };
    if (said.starts_with("rel:")) {
        const std::string r = said.substr(4);
        return beside(r, {".rb", ".jl", ".php", ".zig"});
    }
    if (e == "rs") {
        if (said.starts_with("mod:")) {  // (beside it, or in the folder of its name for a file that is not mod.rs, lib.rs, main.rs)
            const std::string m = said.substr(4), stem = stem_of(from);
            const std::string in = stem == "mod" || stem == "lib" || stem == "main" ? here : (here.empty() ? stem : here + "/" + stem);
            for (const std::string& c : {in + "/" + m + ".rs", in + "/" + m + "/mod.rs"})
                if (all_.contains(normal(c))) return normal(c);
            return {};
        }
        std::string p = said.substr(said.find("::") + 2);  // (crate::a::b::C: the longest of a/b/C.rs, a/b.rs, a.rs, as a file under the crate)
        for (char& c : p)
            if (c == ':') c = '/';
        p = normal(p);
        while (!p.empty()) {
            if (std::string f = ends_in(p + ".rs"); !f.empty()) return f;
            if (std::string f = ends_in(p + "/mod.rs"); !f.empty()) return f;
            const size_t s = p.rfind('/');
            if (s == std::string::npos) break;
            p.resize(s);
        }
        return {};
    }
    if (e == "go") {
        // (module/path/pkg: the folder whose path its end is, the longest such end first)
        std::string best;
        size_t best_len = 0;
        for (const auto& [d, fs] : by_dir_) {
            if (d.empty() || !(said == d || said.ends_with("/" + d) || said.ends_with("/" + d.substr(d.rfind('/') + 1)))) continue;
            const size_t len = said == d || said.ends_with("/" + d) ? d.size() : d.size() - d.rfind('/') - 1;
            if (len <= best_len) continue;
            for (const std::string& f : fs)
                if (f.ends_with(".go") && !f.ends_with("_test.go")) {
                    best = f, best_len = len;
                    break;
                }
        }
        return best;
    }
    if (said.starts_with(".") || said.starts_with("/")) {  // (JavaScript's, Dart's, a relative path)
        return beside(said, {".ts", ".tsx", ".js", ".jsx", ".mjs", ".cjs", ".mts", ".vue", ".svelte", ".dart", "/index.ts", "/index.tsx", "/index.js"});
    }
    if (e == "dart" && said.starts_with("package:")) {
        const size_t s = said.find('/');
        return s == std::string::npos ? std::string() : ends_in("lib/" + said.substr(s + 1));
    }
    std::string p = said;  // (a.b.C, a/b, A\B\C)
    const bool dotted = e == "java" || e == "kt" || e == "kts" || e == "scala" || e == "hs" || e == "lua";
    for (char& c : p)
        if ((dotted && c == '.') || c == '\\') c = '/';
    for (const char* x : {".java", ".kt", ".scala", ".hs", ".lua", "/init.lua", ".rb", ".php", ".ts", ".js"})
        if (std::string f = ends_in(p + x); !f.empty()) return f;
    return {};
}

std::vector<ArchDep> ArchResolver::deps(const std::string& path, const std::string& text) const {
    std::vector<ArchDep> out;
    const Lang l = lang_of(path);
    const std::string t = l == kOther ? text : uncommented(text, l);
    std::set<std::string> seen;
    auto add = [&](const std::string& to, size_t off) {
        if (to.empty() || to == path || !seen.insert(to).second) return;
        out.push_back({path, to, line_at(t, off), line_text(text, off)});
    };
    if (l == kOther) {
        for (const Said& s : other_imports(path, t)) add(other(path, s.what), s.off);
        return out;
    }
    if (l == kC) {
        for (size_t at = t.find("#"); at != std::string::npos; at = t.find('#', at + 1)) {
            size_t i = at + 1;
            while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) ++i;
            if (t.compare(i, 7, "include") != 0) continue;
            size_t before = at;  // (first on its line, not in the middle of a string)
            while (before > 0 && (t[before - 1] == ' ' || t[before - 1] == '\t')) --before;
            if (before > 0 && t[before - 1] != '\n') continue;
            i += 7;
            while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) ++i;
            if (i >= t.size() || (t[i] != '"' && t[i] != '<')) continue;
            const char close = t[i] == '"' ? '"' : '>';
            const size_t e = t.find(close, i + 1);
            if (e == std::string::npos || t.find('\n', i) < e) continue;
            add(include(path, t.substr(i + 1, e - i - 1), close == '>'), at);
        }
        // (import a.b; and import :part;: the unit that declares it; an
        // implementation unit depends on its interface too.)
        if (text.find("module") != std::string::npos || text.find("import") != std::string::npos) {
            const CxxUnit u = cxx_module_unit(text);
            auto at_line = [&](u32 line) {
                size_t off = 0;
                for (u32 k = 1; k < line && off != std::string::npos; ++k) off = t.find('\n', off) == std::string::npos ? std::string::npos : t.find('\n', off) + 1;
                return off == std::string::npos ? 0 : off;
            };
            for (const auto& [m, line] : u.imports) add(cxx_module_file(units_, m), at_line(line));
            if (!u.module.empty() && !u.exported && u.module.find(':') == std::string::npos) add(cxx_module_file(units_, u.module), 0);
        }
    } else if (l == kPy) {
        // import a.b[, c] / from a.b import c / from . import c / from .x import y
        for (size_t at = 0; at < t.size();) {
            size_t e = t.find('\n', at);
            if (e == std::string::npos) e = t.size();
            std::string ln = trim(std::string_view(t).substr(at, e - at));
            const size_t said_at = at;
            if (const size_t open = ln.find('('); open != std::string::npos && ln.starts_with("from ")) {  // (from a import (b,\n c): its lines as one)
                const size_t from = t.find('(', at), close = t.find(')', from);
                if (close != std::string::npos) {
                    ln = ln.substr(0, open) + " " + t.substr(from + 1, close - from - 1);  // (a blank between: "import(b)" too)
                    std::ranges::replace(ln, '\n', ' ');
                    e = std::min(t.size(), t.find('\n', close));
                }
            }
            bool relative = false;
            std::vector<std::string> mods;
            if (ln.starts_with("import ")) {
                std::string rest = ln.substr(7);
                for (size_t s = 0; s <= rest.size();) {
                    size_t c = rest.find(',', s);
                    if (c == std::string::npos) c = rest.size();
                    std::string m = trim(std::string_view(rest).substr(s, c - s));
                    if (const size_t as = m.find(" as "); as != std::string::npos) m.resize(as);
                    mods.push_back(trim(m));
                    s = c + 1;
                }
            } else if (ln.starts_with("from ")) {
                const size_t imp = ln.find(" import ");
                if (imp != std::string::npos) {
                    std::string m = trim(std::string_view(ln).substr(5, imp - 5));
                    const std::string names = trim(std::string_view(ln).substr(imp + 8));
                    if (m.starts_with('.')) {  // (relative: from the file's package)
                        relative = true;
                        size_t dots = 0;
                        while (dots < m.size() && m[dots] == '.') ++dots;
                        std::string pkg = dir_of(path);
                        for (size_t d = 1; d < dots; ++d) pkg = dir_of(pkg);
                        for (char& c : pkg)
                            if (c == '/') c = '.';
                        m = pkg + (pkg.empty() || dots == m.size() ? "" : ".") + m.substr(dots);
                    }
                    mods.push_back(m);
                    for (size_t s = 0; s <= names.size();) {  // (from pkg import mod: pkg.mod where it is a module)
                        size_t c = names.find(',', s);
                        if (c == std::string::npos) c = names.size();
                        std::string n = trim(std::string_view(names).substr(s, c - s));
                        if (const size_t as = n.find(" as "); as != std::string::npos) n.resize(as);
                        n = trim(n);
                        if (!n.empty() && n != "*") mods.push_back(m.empty() ? n : m + "." + n);
                        s = c + 1;
                    }
                }
            }
            for (std::string m : mods) {
                while (!m.empty()) {
                    if (const std::string file = py_module(path, m, relative); !file.empty()) {
                        add(file, said_at);
                        break;
                    }
                    const size_t d = m.rfind('.');
                    if (d == std::string::npos) break;
                    m.resize(d);
                }
            }
            at = e + 1;
        }
    } else if (l == kM) {
        for (size_t i = 0; i < t.size();) {
            if (!std::isalpha(static_cast<unsigned char>(t[i])) || (i > 0 && (word_char(t[i - 1]) || t[i - 1] == '.'))) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < t.size() && word_char(t[j])) ++j;
            if (const auto it = m_funcs_.find(t.substr(i, j - i)); it != m_funcs_.end()) add(it->second, i);
            i = j;
        }
    } else if (l == kHdl) {
        // (a module's name, then maybe #( … ), then an instance's name and its ()
        for (size_t i = 0; i < t.size();) {
            if (!(std::isalpha(static_cast<unsigned char>(t[i])) || t[i] == '_') || (i > 0 && (word_char(t[i - 1]) || t[i - 1] == '.' || t[i - 1] == '$' || t[i - 1] == '`'))) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < t.size() && word_char(t[j])) ++j;
            const std::string w = t.substr(i, j - i);
            const auto it = hdl_mods_.find(w);
            if (it != hdl_mods_.end()) {
                size_t k = j;
                while (k < t.size() && std::isspace(static_cast<unsigned char>(t[k]))) ++k;
                if (k < t.size() && t[k] == '#') {
                    k = t.find('(', k);
                    int depth = 0;
                    for (; k != std::string::npos && k < t.size(); ++k) {
                        if (t[k] == '(') ++depth;
                        else if (t[k] == ')' && --depth == 0) break;
                    }
                    if (k == std::string::npos || k >= t.size()) break;
                    ++k;
                    while (k < t.size() && std::isspace(static_cast<unsigned char>(t[k]))) ++k;
                }
                size_t n = k;
                while (n < t.size() && word_char(t[n])) ++n;
                size_t p = n;
                while (p < t.size() && (std::isspace(static_cast<unsigned char>(t[p])) || t[p] == '[' || t[p] == ']' || t[p] == ':' || std::isdigit(static_cast<unsigned char>(t[p])))) ++p;
                // (not "module name (" itself: the word before is not module)
                const bool decl = i >= 7 && t.compare(i - 7, 6, "module") == 0;
                if (n > k && p < t.size() && t[p] == '(' && !decl) add(it->second, i);
            }
            i = j;
        }
    }
    return out;
}

std::vector<ArchDep> arch_deps(const std::vector<ArchFile>& files) {
    ArchResolver r;
    for (const ArchFile& f : files) r.add(f.path, arch_facts(f.path, f.text));
    std::vector<ArchDep> out;
    for (const ArchFile& f : files) {
        std::vector<ArchDep> ds = r.deps(f.path, f.text);
        out.insert(out.end(), std::make_move_iterator(ds.begin()), std::make_move_iterator(ds.end()));
    }
    return out;
}

// ---------------------------------------------------------------- history

std::vector<std::vector<std::string>> arch_commits(std::string_view log, size_t widest) {
    std::vector<std::vector<std::string>> out;
    std::vector<std::string> cur;
    bool in = false;
    auto flush = [&] {
        if (in && !cur.empty() && cur.size() <= widest) {
            std::ranges::sort(cur);
            cur.erase(std::ranges::unique(cur).begin(), cur.end());
            out.push_back(std::move(cur));
        }
        cur.clear();
    };
    for (size_t at = 0; at <= log.size();) {
        size_t e = log.find('\n', at);
        if (e == std::string_view::npos) e = log.size();
        const std::string ln = trim(log.substr(at, e - at));
        at = e + 1;
        if (ln.starts_with("@@")) {
            flush();
            in = true;
            continue;
        }
        if (!ln.empty() && in) cur.push_back(ln);
    }
    flush();
    return out;
}

std::map<std::string, u32> arch_churn(const std::vector<std::vector<std::string>>& commits) {
    std::map<std::string, u32> out;
    for (const auto& c : commits)
        for (const std::string& f : c) ++out[f];
    return out;
}

std::vector<ArchCoupling> arch_coupled(const std::vector<std::vector<std::string>>& commits, const std::string& file, u32 least) {
    std::map<std::string, u32> with;
    u32 of = 0;
    for (const auto& c : commits) {
        if (!std::ranges::binary_search(c, file)) continue;
        ++of;
        for (const std::string& f : c)
            if (f != file) ++with[f];
    }
    std::vector<ArchCoupling> out;
    for (const auto& [f, n] : with)
        if (n >= least && n * 3 >= of) out.push_back({f, n, of});
    std::ranges::sort(out, [](const ArchCoupling& a, const ArchCoupling& b) { return a.together != b.together ? a.together > b.together : a.other < b.other; });
    return out;
}

std::vector<ArchPair> arch_pairs(const std::vector<std::vector<std::string>>& commits, u32 least) {
    std::map<std::pair<std::string, std::string>, u32> together;
    const std::map<std::string, u32> churn = arch_churn(commits);
    for (const auto& c : commits)
        for (size_t i = 0; i < c.size(); ++i)
            for (size_t j = i + 1; j < c.size(); ++j) ++together[{c[i], c[j]}];
    std::vector<ArchPair> out;
    for (const auto& [ab, n] : together) {
        if (n < least) continue;
        const u32 oa = churn.at(ab.first), ob = churn.at(ab.second);
        if (n * 3 < std::min(oa, ob)) continue;
        out.push_back({ab.first, ab.second, n, oa, ob});
    }
    std::ranges::sort(out, [](const ArchPair& a, const ArchPair& b) { return a.together != b.together ? a.together > b.together : std::tie(a.a, a.b) < std::tie(b.a, b.b); });
    return out;
}

// ---------------------------------------------------------------- the matrix

std::string arch_module(const std::string& path, int depth) {
    std::string out;
    size_t at = 0;
    for (int d = 0; d < depth; ++d) {
        const size_t s = path.find('/', at);
        if (s == std::string::npos) break;
        out = path.substr(0, s);
        at = s + 1;
    }
    return out.empty() ? std::string(".") : out;
}

ArchDsm arch_dsm(const std::vector<ArchDep>& deps, int depth) {
    ArchDsm m;
    std::set<std::string> names;
    std::map<std::pair<std::string, std::string>, std::vector<ArchDep>> by;
    for (const ArchDep& d : deps) {
        const std::string a = arch_module(d.from, depth), b = arch_module(d.to, depth);
        names.insert(a), names.insert(b);
        if (a != b) by[{a, b}].push_back(d);
    }
    std::vector<std::string> all(names.begin(), names.end());
    const size_t n = all.size();
    std::map<std::string, size_t> ix;
    for (size_t i = 0; i < n; ++i) ix[all[i]] = i;
    std::vector<std::vector<size_t>> out(n);
    for (const auto& [ab, ds] : by) out[ix[ab.first]].push_back(ix[ab.second]);
    int comps = 0;
    const std::vector<int> comp = arch_components(out, &comps);  // (a ring of modules is a cycle)
    // (Tarjan's numbers a component after those it depends on: lower first is what is depended on before what depends on it, so a cell above the diagonal is a cycle's.)
    std::vector<size_t> order(n);
    for (size_t i = 0; i < n; ++i) order[i] = i;
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return comp[a] != comp[b] ? comp[a] < comp[b] : all[a] < all[b]; });
    std::vector<int> size(static_cast<size_t>(comps), 0);
    for (size_t i = 0; i < n; ++i) ++size[static_cast<size_t>(comp[i])];
    m.names.resize(n), m.cycle.assign(n, -1), m.cells.assign(n, std::vector<u32>(n, 0)), m.why.resize(n * n);
    std::vector<size_t> pos(n);
    for (size_t k = 0; k < n; ++k) pos[order[k]] = k, m.names[k] = all[order[k]];
    for (size_t k = 0; k < n; ++k)
        if (size[static_cast<size_t>(comp[order[k]])] > 1) m.cycle[k] = comp[order[k]];
    for (const auto& [ab, ds] : by) {
        const size_t r = pos[ix[ab.first]], c = pos[ix[ab.second]];
        m.cells[r][c] = static_cast<u32>(ds.size());
        m.why[r * n + c] = ds;
    }
    return m;
}

// ---------------------------------------------------------------- reflexion

bool arch_sketch(std::string_view md, ArchSketch* out, std::string* why) {
    *out = {};
    bool chart = false, map = false;
    std::string fence;
    auto box = [&](const std::string& b) {
        if (std::ranges::find(out->boxes, b) == out->boxes.end()) out->boxes.push_back(b);
    };
    // (a node's id: before its [label], (label) or {label})
    auto node = [](std::string s) {
        s = trim(s);
        const size_t open = s.find_first_of("[({>");
        return trim(std::string_view(s).substr(0, open));
    };
    for (size_t at = 0; at <= md.size();) {
        size_t e = md.find('\n', at);
        if (e == std::string_view::npos) e = md.size();
        const std::string ln = trim(md.substr(at, e - at));
        at = e + 1;
        if (ln.starts_with("```")) {
            if (!fence.empty()) {
                fence.clear();
                continue;
            }
            fence = trim(std::string_view(ln).substr(3));
            if (fence.empty()) fence = "-";
            continue;
        }
        if (fence == "mermaid" && !chart) {
            if (ln.starts_with("flowchart") || ln.starts_with("graph")) {
                chart = true;
                continue;
            }
        }
        if (fence == "mermaid" && chart) {
            if (ln.empty() || ln.starts_with("%%") || ln.starts_with("style") || ln.starts_with("classDef") || ln.starts_with("linkStyle") || ln.starts_with("class ") ||
                ln.starts_with("subgraph") || ln == "end" || ln.starts_with("direction"))
                continue;
            // A --> B, A -->|text| B, A -- text --> B, A --> B --> C
            std::string rest = ln;
            std::string last;
            for (;;) {
                const size_t arrow = rest.find("-->");
                const size_t dotted = rest.find("-.->");
                const size_t thick = rest.find("==>");
                const size_t a = std::min({arrow, dotted, thick});
                if (a == std::string::npos) {
                    const std::string n = node(rest);
                    if (!n.empty()) {
                        box(n);
                        if (!last.empty()) out->edges.insert({last, n});
                    }
                    break;
                }
                std::string left = rest.substr(0, a);
                if (const size_t t = left.find(" -- "); t != std::string::npos) left.resize(t);  // (A -- text --> B)
                const std::string from = node(left);
                if (!from.empty()) {
                    box(from);
                    if (!last.empty()) out->edges.insert({last, from});
                }
                rest = rest.substr(a + (a == dotted ? 4 : 3));
                rest = trim(rest);
                if (rest.starts_with('|')) {
                    const size_t c = rest.find('|', 1);
                    rest = c == std::string::npos ? std::string() : trim(std::string_view(rest).substr(c + 1));
                }
                // (the next node is last's target)
                size_t n_end = 0;
                while (n_end < rest.size() && (word_char(rest[n_end]) || rest[n_end] == '-' || rest[n_end] == '.')) {
                    if (rest.compare(n_end, 3, "-->") == 0 || rest.compare(n_end, 4, "-.->") == 0) break;
                    ++n_end;
                }
                const std::string to = trim(std::string_view(rest).substr(0, n_end));
                if (!from.empty() && !to.empty()) out->edges.insert({from, to}), box(to);
                last = to;
                rest = rest.substr(n_end);
                // (a label after it: skip to the next arrow)
                if (!rest.empty() && (rest[0] == '[' || rest[0] == '(' || rest[0] == '{')) {
                    const char close = rest[0] == '[' ? ']' : rest[0] == '(' ? ')' : '}';
                    const size_t c = rest.find(close);
                    rest = c == std::string::npos ? std::string() : rest.substr(c + 1);
                }
                if (rest.find("-->") == std::string::npos && rest.find("-.->") == std::string::npos && rest.find("==>") == std::string::npos) break;
                // (A --> B --> C: B is the next edge's start)
                rest = last + " " + trim(rest);
                last.clear();
            }
            continue;
        }
        if (fence == "map" || fence == "blit-map") {
            map = true;
            if (ln.empty() || ln.starts_with('#')) continue;
            const size_t arrow = ln.find("->");
            if (arrow == std::string::npos) continue;
            const std::string g = trim(std::string_view(ln).substr(0, arrow)), b = trim(std::string_view(ln).substr(arrow + 2));
            if (!g.empty() && !b.empty()) out->map.emplace_back(g, b), box(b);
        }
    }
    if (!chart) return *why = "No ```mermaid flowchart in it: the architecture as boxes and the arrows allowed between them", false;
    if (!map) return *why = "No ```map block in it: a line \"glob -> Box\" for each part of the project (src/hal/** -> HAL)", false;
    return true;
}

ArchReflexion arch_reflexion(const ArchSketch& s, const std::vector<ArchDep>& deps) {
    ArchReflexion r;
    std::map<std::string, std::string> box_of;
    std::set<std::string> unmapped;
    auto find = [&](const std::string& f) -> std::string {
        if (const auto it = box_of.find(f); it != box_of.end()) return it->second;
        std::string b;
        for (const auto& [g, box] : s.map)
            if (Finder::glob(g, f)) {
                b = box;
                break;
            }
        box_of[f] = b;
        if (b.empty()) unmapped.insert(f);
        return b;
    };
    std::set<std::pair<std::string, std::string>> seen;
    for (const ArchDep& d : deps) {
        const std::string a = find(d.from), b = find(d.to);
        if (a.empty() || b.empty() || a == b) continue;
        seen.insert({a, b});
        if (s.edges.contains({a, b})) r.convergent.insert({a, b});
        else r.divergent[{a, b}].push_back(d);
    }
    for (const auto& e : s.edges)
        if (!seen.contains(e)) r.absent.insert(e);
    r.unmapped.assign(unmapped.begin(), unmapped.end());
    return r;
}

std::string arch_reflexion_mermaid(const ArchSketch& s, const ArchReflexion& r) {
    std::string out = "flowchart TD\n";
    int n = 0;
    std::vector<int> red, dotted;
    for (const std::string& b : s.boxes) out += "    " + b + "\n";
    for (const auto& e : s.edges) {
        if (r.absent.contains(e)) {
            out += "    " + e.first + " -.->|absent| " + e.second + "\n";
            dotted.push_back(n++);
        } else {
            out += "    " + e.first + " --> " + e.second + "\n";
            ++n;
        }
    }
    for (const auto& [e, ds] : r.divergent) {
        out += "    " + e.first + " -->|" + std::to_string(ds.size()) + (ds.size() == 1 ? " dependency" : " dependencies") + " not in the sketch| " + e.second + "\n";
        red.push_back(n++);
    }
    auto list = [](const std::vector<int>& v) {
        std::string t;
        for (const int i : v) t += (t.empty() ? "" : ",") + std::to_string(i);
        return t;
    };
    if (!red.empty()) out += "    linkStyle " + list(red) + " stroke:#e5534b,stroke-width:2px,color:#e5534b\n";
    if (!dotted.empty()) out += "    linkStyle " + list(dotted) + " stroke:#8b949e\n";
    return out;
}

// ---------------------------------------------------------------- Markdown's references

std::set<std::string> arch_words(const std::vector<ArchFile>& files) {
    std::set<std::string> out;
    for (const ArchFile& f : files)
        for (size_t i = 0; i < f.text.size();) {
            if (!(std::isalpha(static_cast<unsigned char>(f.text[i])) || f.text[i] == '_')) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < f.text.size() && word_char(f.text[j])) ++j;
            if (j - i >= 2) out.insert(f.text.substr(i, j - i));
            i = j;
        }
    return out;
}

std::vector<ArchStale> arch_stale_refs(std::string_view md, const std::string& md_dir, const std::string& root, const std::set<std::string>& known) {
    std::vector<ArchStale> out;
    bool fenced = false;
    u32 line = 0;
    for (size_t at = 0; at <= md.size();) {
        size_t e = md.find('\n', at);
        if (e == std::string_view::npos) e = md.size();
        const std::string_view ln = md.substr(at, e - at);
        at = e + 1;
        ++line;
        if (trim(ln).starts_with("```")) {
            fenced = !fenced;
            continue;
        }
        if (fenced) continue;
        for (size_t i = 0; i < ln.size(); ++i) {
            if (ln[i] != '`') continue;
            const size_t close = ln.find('`', i + 1);
            if (close == std::string_view::npos) break;
            const std::string ref = trim(ln.substr(i + 1, close - i - 1));
            i = close;
            if (ref.empty() || ref.find(' ') != std::string::npos || ref.size() > 120) continue;
            if (ref.starts_with("/") || ref.starts_with("~")) continue;  // (a file of the machine's, not of the project)
            const std::string e2 = ext_of(ref);
            const bool pathy = (ref.find('/') != std::string::npos && ref.find("://") == std::string::npos && !ref.starts_with("-")) ||
                               (lang_of(ref) != kNone || e2 == "md" || e2 == "json" || e2 == "toml" || e2 == "yaml" || e2 == "yml" || e2 == "txt" || e2 == "cmake" || e2 == "xdc" ||
                                e2 == "ld" || e2 == "ioc");
            if (pathy) {
                std::string p = ref;
                if (const size_t c = p.find(':'); c != std::string::npos) p.resize(c);  // (src/a.c:12)
                if (p.find('*') != std::string::npos || p.find('<') != std::string::npos || p.find('$') != std::string::npos || p.find('{') != std::string::npos) continue;
                if (p.find('/') == std::string::npos && lang_of(p) == kNone) continue;  // (a bare "config.json": too often a name, not a path here)
                if (fs_kind(md_dir + "/" + p) == 0 && fs_kind(root + "/" + p) == 0) {
                    // (a file's name alone: anywhere in the project is enough)
                    if (p.find('/') == std::string::npos && known.contains("\x01" + p)) continue;
                    out.push_back({line, ref, "no such file"});
                }
                continue;
            }
            // A name: foo(), Foo::bar, pkg.mod.func (its last part), a CONSTANT.
            std::string name = ref;
            const bool call = name.ends_with("()");
            if (call) name.resize(name.size() - 2);
            const bool scoped = name.find("::") != std::string::npos;
            if (!call && !scoped) continue;
            if (const size_t s = name.rfind("::"); s != std::string::npos) name = name.substr(s + 2);
            if (const size_t s = name.rfind('.'); s != std::string::npos) name = name.substr(s + 1);
            if (name.empty() || !std::ranges::all_of(name, word_char) || std::isdigit(static_cast<unsigned char>(name[0]))) continue;
            if (!known.contains(name)) out.push_back({line, ref, "no source file has " + name});
        }
    }
    return out;
}

}  // namespace blit
