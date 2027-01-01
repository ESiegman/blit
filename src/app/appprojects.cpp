// Several projects in one session: other folders beside the first (VS
// Code's multi-root workspace), each a top folder of its own in the Files
// tab, its files in Go to file and Search in files, its repository in the
// Git tab while a file of it is in front; kept in the first folder's
// session. And a folder opened in a new window: another blit, its own
// session, beside this one.
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>

#include "appprojects.hpp"
#include "git.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "treehost.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"
#include "strutil.hpp"
#include "process.hpp"

namespace blit {

namespace {

// A path as it is shown: "~" for the home folder.
std::string tilde(const std::string& path) {
    if (tree_address(path)) return tree_shown(path);
    return tilde_path(path);
}

}  // namespace

// "Add a folder beside the project…": another folder beside the first, a top
// folder of its own in the Files tab.
void FoldersFeature::add() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open a folder first: the folders added go beside it", 1);
    status_.ask_folder("Folder to add beside " + base_name(*root), tilde(parent_of(*root)) + "/", [this](const std::string& chosen) -> std::string {
        if (chosen.empty()) return {};
        std::string path = full_path(chosen);
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        const std::string* first = workspace_.open_folder();
        if (!first) return {};
        if (tree_address(path)) return panels_.browse_tree(path), std::string();
        if (path == *first || path_within(path, *first)) return tilde(path) + " is in the session's folder already";
        if (fs_kind(path) != 2 && !is_remote(path)) return tilde(path) + " is not a folder";
        std::vector<std::string> extras = workspace_.extra_folders();
        if (std::ranges::find(extras, path) != extras.end()) return tilde(path) + " is in the session already";
        extras.push_back(path);
        workspace_.set_extra_folders(extras, true);
        status_.notify("Added " + tilde(path) + " to the session: Go to file, Search in files and the Git tab take it in");
        return {};
    });
}

// "Remove a folder added beside the project…": one of those added (its tabs stay).
void FoldersFeature::remove() {
    std::vector<std::string> extras = workspace_.extra_folders();
    if (extras.empty()) return status_.notify("The session has one folder: Add a folder beside the project… puts another beside it", 1);
    std::vector<std::string> items;
    for (const std::string& e : extras) items.push_back(tree_address(e) ? tree_shown(e) : base_name(e) + " \xC2\xB7 " + tilde(e));
    status_.choose("Folder to take out of the session", std::move(items), [this, extras](int i) {
        if (i < 0 || static_cast<size_t>(i) >= extras.size()) return;
        std::vector<std::string> left = extras;
        left.erase(left.begin() + i);
        workspace_.set_extra_folders(left, false);
        status_.notify("Took " + tilde(extras[static_cast<size_t>(i)]) + " out of the session");
    });
}

// "Open a folder in a new window…": another blit on it, with its own
// session, beside this one (this window keeps its folder).
void FoldersFeature::window() {
    const std::string* root = workspace_.open_folder();
    const std::string here = root ? *root : workspace_.default_workdir();
    status_.ask_folder("Folder to open in a new window", here.empty() ? std::string() : tilde(parent_of(here)) + "/", [this](const std::string& chosen) -> std::string {
        if (chosen.empty()) return {};
        const std::string path = full_path(chosen);
        if (!workspace_.windowed()) return (void)std::fprintf(stderr, "blit: opens %s in a new window\n", path.c_str()), std::string();  // (a test run's: said, not started)
        const std::string self = program_path();
        if (self.empty() || !process_start_apart({self, path})) return status_.notify("Could not start another blit for " + tilde(path), 1), std::string();
        status_.notify("Opening " + tilde(path) + " in a new window");
        return {};
    });
}

}  // namespace blit
