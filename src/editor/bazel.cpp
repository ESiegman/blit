#include "bazel.hpp"

#include <filesystem>
#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>

#include "cxxtext.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kRoots[] = {"MODULE.bazel", "WORKSPACE.bazel", "WORKSPACE"};
constexpr size_t kMostPrograms = 40;  // (rows of the Build tab: "Run a program…" has the rest)

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Starlark's tokens, as much of it as a call's arguments take: a word, a
// string (its text), or one character of punctuation.
struct Scan {
    enum Kind : u8 { kEnd, kWord, kString, kMark };
    std::string_view text;
    size_t at = 0;
    u32 line = 0;
    Kind kind = kEnd;
    std::string value;
    char mark = 0;
    u32 token_line = 0;

    void next() {
        for (;;) {
            while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) line += text[at++] == '\n';
            if (at < text.size() && text[at] == '\\') {
                ++at;
                continue;
            }
            if (at >= text.size() || text[at] != '#') break;
            while (at < text.size() && text[at] != '\n') ++at;
        }
        token_line = line;
        value.clear();
        mark = 0;
        if (at >= text.size()) return void(kind = kEnd);
        const char c = text[at];
        const bool raw = (c == 'r' || c == 'R') && at + 1 < text.size() && (text[at + 1] == '"' || text[at + 1] == '\'');
        if (c == '"' || c == '\'' || raw) return string(raw);
        if (word_char(c)) {
            const size_t from = at;
            while (at < text.size() && word_char(text[at])) ++at;
            value = std::string(text.substr(from, at - from));
            kind = kWord;
            return;
        }
        mark = c;
        ++at;
        kind = kMark;
    }

private:
    void string(bool raw) {
        kind = kString;
        at += raw;
        const char q = text[at];
        const std::string three(3, q);
        const bool longer = text.substr(at, 3) == three;
        at += longer ? 3 : 1;
        while (at < text.size()) {
            if (longer ? text.substr(at, 3) == three : text[at] == q) {
                at += longer ? 3 : 1;
                return;
            }
            if (text[at] == '\n' && !longer) return;  // (never closed)
            if (text[at] == '\\' && at + 1 < text.size() && !raw) {
                const char e = text[++at];
                if (e == '\n') ++line;
                else value += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                ++at;
                continue;
            }
            line += text[at] == '\n';
            value += text[at++];
        }
    }
};

bool opens(char c) { return c == '(' || c == '[' || c == '{'; }
bool closes(char c) { return c == ')' || c == ']' || c == '}'; }

// One argument's value, from the scan's token to the comma after it or the
// call's end: its strings if it is one or a plain list of them.
struct ArgValue {
    std::vector<std::string> strings;
    std::string word;    // (True, a variable)
    bool plain = true;   // (nothing but strings, or one word)
};
ArgValue arg_value(Scan& s) {
    ArgValue v;
    int depth = 0;
    size_t tokens = 0;
    for (; s.kind != Scan::kEnd; s.next(), ++tokens) {
        if (s.kind == Scan::kMark) {
            if (depth == 0 && (s.mark == ',' || s.mark == ')')) break;
            if (opens(s.mark)) ++depth;
            if (closes(s.mark)) --depth;
            if (s.mark == ',' || s.mark == '[' || s.mark == ']') continue;
            v.plain = false;
        } else if (s.kind == Scan::kString) {
            v.strings.push_back(s.value);
        } else {
            if (tokens) v.plain = false;
            v.word = s.value;
        }
    }
    if (!v.word.empty() && !v.strings.empty()) v.plain = false;
    return v;
}

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

// Every BUILD file under the folder, each after a line with its path (one
// command: on another machine a round trip a folder would take minutes).
// Folders that are other workspaces are named, and left out below.
constexpr const char* kRead =
    "find . \\( -name '.?*' -o -name node_modules \\) -prune -o -type f \\( -name BUILD -o -name BUILD.bazel -o -name MODULE.bazel -o -name WORKSPACE -o -name WORKSPACE.bazel \\) -print 2>/dev/null"
    " | head -n 5000 | while IFS= read -r f; do echo \"blit-bazel-file $f\"; case \"$f\" in */BUILD|*/BUILD.bazel) cat \"$f\"; echo ;; esac; done";

// The packages with a program in them: (from the workspace, its BUILD file's text).
std::vector<std::pair<std::string, std::string>> packages_of(const std::string& root) {
    std::string printed;
    if (!fs_run(root, kRead, &printed, 30'000) && printed.empty()) return {};
    std::map<std::string, std::string> found;  // (by folder: BUILD.bazel is the one read where both are)
    std::set<std::string> apart;
    std::string* into = nullptr;
    each_line(printed, [&](std::string_view l) {
        if (!l.starts_with("blit-bazel-file ./")) {
            if (into) into->append(l).push_back('\n');
            return;
        }
        into = nullptr;
        const std::string_view path = l.substr(18), name = path_base(path);
        const std::string dir = path == name ? std::string() : std::string(path_dir(path));
        if (std::ranges::find(kRoots, name) != std::end(kRoots)) {
            if (!dir.empty()) apart.insert(dir);
            return;
        }
        if (name == "BUILD" && found.contains(dir)) return;
        into = &found[dir];
        into->clear();
    });
    std::vector<std::pair<std::string, std::string>> out;
    for (auto& [dir, text] : found)
        if (std::ranges::none_of(apart, [&](const std::string& a) { return dir == a || dir.starts_with(a + "/"); })) out.emplace_back(dir, std::move(text));
    return out;
}

// A rule whose program is one file of machine code, put at bazel-bin/PACKAGE/NAME
// by its rule: run and debugged by itself. (A macro over one, "my_cc_binary", too.
// Another language's is a script or a folder Bazel lays out: bazel run knows how.)
bool native_binary(std::string_view kind) {
    return std::ranges::any_of(std::initializer_list<std::string_view>{"cc_binary", "rust_binary", "swift_binary", "d_binary"}, [&](std::string_view k) { return kind == k || (kind.ends_with(k) && kind[kind.size() - k.size() - 1] == '_'); });
}

}  // namespace

std::vector<BazelTarget> bazel_targets(std::string_view text) {
    std::vector<BazelTarget> out;
    Scan s;
    s.text = text;
    s.next();
    int depth = 0;
    while (s.kind != Scan::kEnd) {
        if (s.kind == Scan::kMark) {
            depth += opens(s.mark) ? 1 : closes(s.mark) ? -1 : 0;
            depth = std::max(depth, 0);
            s.next();
            continue;
        }
        if (s.kind != Scan::kWord || depth > 0) {
            s.next();
            continue;
        }
        BazelTarget t;
        t.kind = s.value;
        t.line = s.token_line;
        s.next();
        while (s.kind == Scan::kMark && s.mark == '.') {  // (native.cc_library)
            s.next();
            if (s.kind == Scan::kWord) t.kind = s.value, s.next();
        }
        if (s.kind != Scan::kMark || s.mark != '(') continue;
        s.next();
        while (s.kind != Scan::kEnd && !(s.kind == Scan::kMark && s.mark == ')')) {
            std::string key;
            if (s.kind == Scan::kWord) {
                const Scan was = s;
                key = s.value;
                s.next();
                if (s.kind == Scan::kMark && s.mark == '=') s.next();
                else key.clear(), s = was;
            }
            const ArgValue v = arg_value(s);
            if (key == "name" && v.plain && v.strings.size() == 1) t.name = v.strings[0];
            if (key == "args" && v.plain && std::ranges::none_of(v.strings, [](const std::string& a) { return a.find("$(") != std::string::npos; })) t.args = v.strings;
            if (key == "tags") t.tags = v.strings;
            if (key == "linkshared") t.shared = v.word == "True" || v.word == "1";
            if (s.kind == Scan::kMark && s.mark == ',') s.next();
        }
        s.next();
        static constexpr std::string_view kNone[] = {"load", "package", "exports_files", "licenses", "package_group", "module", "workspace", "bazel_dep", "alias", "glob", "select", "print", "fail"};
        if (!t.name.empty() && std::ranges::find(kNone, t.kind) == std::end(kNone)) out.push_back(std::move(t));
    }
    return out;
}

std::string bazel_label(std::string_view package, std::string_view name) { return "//" + std::string(package) + ":" + std::string(name); }

std::string bazel_label_of(std::string_view label) {
    while (label.starts_with("@")) {
        const size_t at = label.find_first_not_of('@');
        if (label.substr(std::min(at, label.size())).starts_with("//")) label.remove_prefix(at);
        else break;  // (another repository's: its name is part of it)
    }
    return std::string(label);
}

bool bazel_workspace(const std::vector<FsEntry>& files) {
    return std::ranges::any_of(files, [](const FsEntry& e) { return !e.dir && std::ranges::find(kRoots, e.name) != std::end(kRoots); });
}

bool bazel_workspace(const std::string& root) {
    return std::ranges::any_of(kRoots, [&](std::string_view f) { return fs_kind(root + "/" + std::string(f)) == 1; });
}

bool bazel_built_apart(const std::string& root, const std::string& program) {
    std::error_code ec;
    const std::string out = std::filesystem::canonical(root + "/bazel-out", ec).string();
    if (ec || program.find("/bazel-bin/") != std::string::npos) return false;
    return std::filesystem::canonical(program, ec).string().starts_with(out + "/") && !ec;
}

bool bazel_file(std::string_view name) { return std::ranges::find(kRoots, name) != std::end(kRoots) || name == "BUILD" || name == "BUILD.bazel" || name == ".bazelrc" || name.ends_with(".bzl"); }

bool find_bazel(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    if (!bazel_workspace(files)) return false;
    auto add = [&](std::string name, std::string cmd) -> BuildTask& {
        BuildTask t;
        t.system = "Bazel";
        t.name = std::move(name);
        t.cmd = std::move(cmd);
        out.push_back(std::move(t));
        return out.back();
    };
    // (Exit 3: a package that cannot be read, the rest listed.)
    add("Build", "bazel build //...").def = true;
    add("Test", "bazel test //... --keep_going --test_output=errors");
    add("Build a target\xE2\x80\xA6", "bazel build ${choice}").choices_from = "bazel query 'kind(rule, //...)' --output=label --keep_going --noshow_progress || [ $? -eq 3 ]";
    add("Run a program\xE2\x80\xA6", "bazel run ${choice}").choices_from = "bazel query 'kind(\"_binary rule\", //...)' --output=label --keep_going --noshow_progress || [ $? -eq 3 ]";
    add("Test a target\xE2\x80\xA6", "bazel test --test_output=all ${choice}").choices_from = "bazel query 'tests(//...)' --output=label --keep_going --noshow_progress || [ $? -eq 3 ]";
    add("Clean", "bazel clean");
    std::string host, there;
    const std::string here = split_remote(root, &host, &there) ? there : root;  // (as the machine it runs on names it)
    size_t programs = 0;
    for (const auto& [package, text] : packages_of(root))
        for (const BazelTarget& t : bazel_targets(text)) {
            if (!t.kind.ends_with("_binary") || t.shared || programs == kMostPrograms) continue;
            ++programs;
            const std::string label = bazel_label(package, t.name);
            if (!native_binary(t.kind)) {
                add("Run " + label, "bazel run " + sh_word(label));
                continue;
            }
            // (Built with -c dbg, so that F5 has something to show; the
            // folder's bazel-bin is then that build's.)
            const std::string build = "Build " + label + " (debug)", file = "/bazel-bin/" + (package.empty() ? "" : package + "/") + t.name;
            add(build, "bazel build -c dbg " + sh_word(label));
            // (Bazel splits each of its args as a shell does.)
            std::string args;
            for (const std::string& a : t.args) args += (args.empty() ? "" : " ") + a;
            BuildTask& run = add("Run " + label, sh_word(here + file) + (args.empty() ? "" : " " + args));
            run.config = true;
            run.program = root + file;
            run.args = args;
            run.before = build;
        }
    return true;
}

// ---------------------------------------------------------------- the compile database

namespace {

// (Artifacts left out: with them its answer is some ten times longer.)
constexpr std::string_view kQueryMark = "blit-bazel-aquery";

std::string id_of(json::Value v) { return v.is_string() ? std::string(v.str()) : std::to_string(v.integer()); }  // (Bazel before 7: a string)

// A path of Bazel's, where the folder it is from is not the one a command is
// run in: external/... is in its output base, bazel-out/... in its execution
// root (the workspace's own link of that name may be another build's).
struct Places {
    std::string output_base, execroot;
    bool whole(std::string* path) const {
        const std::string_view p = *path;
        if (p.starts_with("external/")) return *path = output_base + "/" + *path, true;
        if (p.starts_with("bazel-out/")) return *path = execroot + "/" + *path, true;
        return false;
    }
    void arg(std::string* a) const {
        if (whole(a)) return;
        for (const std::string_view f : {"-I", "-iquote", "-isystem", "-idirafter", "-include", "-imacros", "-F", "-B", "-L", "--sysroot=", "-resource-dir=", "--gcc-toolchain=", "-fmodule-map-file=", "-fsanitize-ignorelist="}) {
            if (!a->starts_with(f) || a->size() == f.size()) continue;
            std::string rest = a->substr(f.size());
            if (whole(&rest)) return void(*a = std::string(f) + rest);
        }
    }
};

// The compiler a wrapper of Bazel's stands for (macOS's cc_wrapper.sh and
// wrapped_clang, which need what the sandbox sets).
std::string compiler_of(const std::string& path) {
    const std::string_view name = path_base(path);
    if (name == "wrapped_clang_pp") return "clang++";
    if (name == "wrapped_clang" || name == "cc_wrapper.sh" || name == "clang_wrapper.sh") return "clang";
    return path;
}

std::string db_quote(std::string_view s) {
    std::string out;
    json::quote(out, s);
    return out;
}

}  // namespace

std::string bazel_compile_db_command() {
    return "bazel info output_base execution_root --noshow_progress && echo " + std::string(kQueryMark) +
           " && { bazel aquery 'mnemonic(\"(Cpp|Objc|Cuda)Compile\", deps(//...))' --output=jsonproto --include_artifacts=false --keep_going --noshow_progress; r=$?; [ $r -eq 1 ] || [ $r -eq 3 ] || (exit $r); }";
}

std::string bazel_compile_db(std::string_view printed, const std::string& root, std::string* why) {
    Places at;
    const size_t mark = printed.find(kQueryMark);
    each_line(printed.substr(0, mark), [&](std::string_view l) {
        l = str_trim(l);
        if (l.starts_with("output_base: ")) at.output_base = l.substr(13);
        if (l.starts_with("execution_root: ")) at.execroot = l.substr(16);
    });
    json::Doc doc;
    const size_t open = mark == std::string_view::npos ? mark : printed.find('{', mark);
    if (at.output_base.empty() || at.execroot.empty() || open == std::string_view::npos || !doc.parse(std::string(printed.substr(open)))) return *why = "bazel aquery said nothing blit can read", std::string();
    std::set<std::string> tools;  // (configurations of what the build itself runs)
    for (const json::Value c : doc.root()["configuration"])
        if (c["isTool"].boolean() || c["mnemonic"].str().find("-exec") != std::string_view::npos) tools.insert(id_of(c["id"]));
    struct Entry {
        std::string json;
        bool tool = false;
    };
    std::map<std::string, Entry> files;
    for (const json::Value a : doc.root()["actions"]) {
        std::vector<std::string> args;
        for (const json::Value w : a["arguments"]) args.emplace_back(w.str());
        const auto c = std::ranges::find(args, std::string("-c"));
        if (c == args.end() || c + 1 == args.end()) continue;
        std::string file = *(c + 1);
        if (file.starts_with("external/")) continue;  // (other repositories' sources: theirs to build)
        const std::string_view name = path_base(file);
        if (name.ends_with(".h") || name.ends_with(".hpp") || name.ends_with(".hh") || name.ends_with(".S") || name.ends_with(".s")) continue;
        if (!at.whole(&file) && !file.starts_with('/')) file = root + "/" + file;
        const bool tool = tools.contains(id_of(a["configurationId"]));
        if (const auto had = files.find(file); had != files.end() && (tool || !had->second.tool)) continue;
        std::string line = "  {\"directory\":" + db_quote(root) + ",\"file\":" + db_quote(file) + ",\"arguments\":[";
        for (size_t i = 0; i < args.size(); ++i) {
            std::string w = i == 0 ? compiler_of(args[i]) : args[i];
            if (w == "-fno-canonical-system-headers" || w.starts_with("-frandom-seed=") || w.starts_with("DEBUG_PREFIX_MAP_PWD=")) continue;
            if (const u32 n = dependency_option(args, i)) {
                i += n - 1;
                continue;
            }
            if (w == "-isysroot" && i + 1 < args.size() && args[i + 1].find("__BAZEL_") != std::string::npos) {
                ++i;
                continue;
            }
            if (w.find("__BAZEL_") != std::string::npos) continue;
            if (i > 0) at.arg(&w);
            if (i > 0 && args[i - 1] == "-c") w = file;
            line += (i ? "," : "") + db_quote(w);
        }
        files[file] = {line + "]}", tool};
    }
    if (files.empty()) return *why = "no C or C++ file is compiled in this workspace", std::string();
    std::string out = "[\n";
    bool first = true;
    for (const auto& [file, e] : files) out += (first ? "" : ",\n") + e.json, first = false;
    return out + "\n]\n";
}

std::string bazel_db_dir(const std::string& root) { return cache_dir() + "/bazel/" + std::to_string(std::hash<std::string>{}(root)); }

std::string bazel_db_made(const std::string& root) {
    if (root.empty() || is_remote(root) || !bazel_workspace(root)) return {};
    if (fs_kind(root + "/compile_commands.json") == 1) return {};
    const std::string dir = bazel_db_dir(root);
    return fs_kind(dir + "/compile_commands.json") == 1 ? dir : std::string();
}

}  // namespace blit
