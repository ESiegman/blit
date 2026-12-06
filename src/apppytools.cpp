// The Python project's tools (its packages, its builds, a notebook's
// outputs kept out of commits), Valgrind's memcheck, and a commit its
// pre-commit hook stopped: commands of their own, each a tab or a
// terminal's run.
#include "app.hpp"

#include <algorithm>

#include "fsio.hpp"
#include "build.hpp"
#include "remote.hpp"

namespace blit {

struct App::PyTools {
    // A commit its pre-commit hook stopped: the hook's tab, the folder,
    // and the files the commit was of (staged again with the hook's fixes).
    u64 hook_doc = 0;
    std::string hook_root;
    std::vector<std::string> hook_files;
};
App::PyTools& App::pytools() {
    if (!pytools_) pytools_ = std::make_shared<PyTools>();
    return *pytools_;
}
void App::py_packages() {}
void App::py_packages_fill(u64, const std::string&, const std::string&, bool) {}
void App::py_add_dependency(const std::string&) {}
void App::py_build_dist() {}
void App::py_wheel_contents(const std::string&) {}
void App::py_fixture_goto() {}
void App::nb_strip_filter() {}
void App::valgrind_run() {}
void App::valgrind_take(const std::string&, const std::string&) {}
std::string App::pytools_dump(const std::string& what) {
    PyTools& t = pytools();
    if (what == "hook") {
        std::string out = "files:";
        for (const std::string& f : t.hook_files) out += " " + f;
        Doc* d = t.hook_doc ? find_doc(t.hook_doc) : nullptr;
        if (!d) return out + " | no hook tab";
        const std::string text = d->ed.buf.text(0, d->ed.buf.size());
        for (size_t at = 0; at < text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            out += " | " + text.substr(at, nl - at);
            at = nl + 1;
        }
        return out;
    }
    return "pytools_dump: " + what + "?";
}

// ---------------------------------------------------------------- the pre-commit hook

namespace {
// Whether the folder's commits run a hook: git's own pre-commit hook, or
// the pre-commit framework's configuration (installed or not).
bool has_commit_hook(const std::string& root) {
    std::string out;
    return fs_run(root, "[ -e \"$(git rev-parse --git-path hooks/pre-commit 2>/dev/null)\" ] || [ -e .pre-commit-config.yaml ] || [ -e .husky/pre-commit ] || [ -e lefthook.yml ]", &out, 5000);
}
}  // namespace

// A commit stopped by its pre-commit hook: what the hook said, each of its
// checks' lines coloured as it went (pre-commit's "Passed", "Failed",
// "Skipped"), in a tab; the files the commit was of kept, for "Re-stage the
// hook's fixes and commit again".
void App::git_hook_failed(const std::string& said, const std::vector<std::string>& staged, const std::string& root) {
    if (root.empty() || !has_commit_hook(root)) return;
    PyTools& t = pytools();
    t.hook_root = root;
    t.hook_files = staged;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& s, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    put("The commit's pre-commit hook stopped it. Fix what it says (a formatter's changes are made already), then \"Git: Re-stage the hook's fixes and commit again\" (\\ g k).\n\n", 4);
    bool modified = false;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        const std::string line = said.substr(at, nl - at);
        at = nl + 1;
        const bool failed = line.ends_with("Failed") || line.find("- exit code:") != std::string::npos || line.starts_with("error") || line.find(": error") != std::string::npos;
        const bool passed = line.ends_with("Passed");
        const bool quiet = line.ends_with("Skipped") || line.starts_with("- hook id:") || line.starts_with("- duration:");
        modified |= line.find("files were modified by this hook") != std::string::npos;
        put(line + "\n", failed ? 6 : passed ? 5 : quiet ? 4 : 0);
    }
    Doc* d = debug_tab(t.hook_doc, "Pre-commit hook");
    debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), 0, 0);
    d->style_bits[5] = kInkAdded << kCellInkShift;
    d->style_bits[6] = kInkDiagnostic << kCellInkShift;
    if (modified) notify("The pre-commit hook changed files: \\ g k stages its changes and commits again");
    dirty_ = true;
}

// "Git: Re-stage the hook's fixes and commit again": the files the stopped
// commit was of staged again (with what the hook changed in them), and the
// commit tried again with the same message.
void App::git_hook_again() {
    PyTools& t = pytools();
    if (t.hook_root.empty()) return notify("No commit has been stopped by its pre-commit hook");
    std::string cmd = "git add -A --";
    for (const std::string& f : t.hook_files) cmd += " " + sh_word(f);
    std::string out;
    if (!t.hook_files.empty() && !fs_run(t.hook_root, cmd, &out, 20000)) return notify("git add: " + out, 1);
    t.hook_root.clear();
    git_command("commit", {});
}

}  // namespace blit
