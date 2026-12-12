// Git LFS (lfs.hpp): a pointer file opened says so (app.cpp's open_path);
// "Fetch the Git LFS file" gets the one in front (and opens it again, as
// what it is: a picture, a dump's waves...), "Fetch the Git LFS files"
// all of them; the file in front locked and unlocked; the files LFS keeps
// and their locks shown.
#include "app.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "lfs.hpp"

namespace blit {

namespace {
std::string leaf_of(const std::string& p) { return std::string(path_base(p)); }
}  // namespace

// The repository and the file in front, relative to it ("" none).
bool App::lfs_where(std::string* root, std::string* rel) {
    *root = git_root();
    if (root->empty()) {
        const std::string* r = panel_root();
        if (r) *root = *r;
    }
    if (root->empty()) return notify("Not in a Git repository", 1), false;
    rel->clear();
    if (pane_->doc && !pane_->doc->ed.path.empty()) {
        const std::string full = full_path(pane_->doc->ed.path);
        if (full.starts_with(*root + "/")) *rel = full.substr(root->size() + 1);
    }
    return true;
}

void App::lfs_fetch(bool all) {
    std::string root, rel;
    if (!lfs_where(&root, &rel)) return;
    if (!all && rel.empty()) return notify("No file of the repository in front", 1);
    std::vector<std::string> argv = {"git", "lfs", "pull"};
    if (!all) argv.push_back("--include=" + rel);
    notify(all ? std::string("Fetching the Git LFS files\xE2\x80\xA6") : "Fetching " + leaf_of(rel) + "\xE2\x80\xA6");
    const u64 doc = pane_->doc ? pane_->doc->id : 0;
    host_run("", std::move(argv), root, [this, root, rel, all, doc](int code, const std::string& out, const std::string& err) {
        if (code != 0) return notify("git lfs pull: " + (err.empty() ? out : err), 1);
        if (all) return notify("The Git LFS files are fetched");
        LfsPointer still;
        const std::string full = root + "/" + rel;
        if (lfs_pointer_here(full, &still)) return notify(leaf_of(rel) + " is still a pointer: the LFS server did not give it (git lfs pull said: " + (err.empty() ? out : err) + ")", 1);
        // (Opened again as what it now is.)
        for (const std::unique_ptr<Pane>& p : panes_)
            for (size_t i = 0; i < p->docs.size(); ++i)
                if (p->docs[i]->id == doc) {
                    Pane* const keep = pane_;
                    pane_ = p.get();
                    tab_close(i, true);
                    pane_ = keep;
                    break;
                }
        open_path(full.c_str());
        notify("Fetched " + leaf_of(rel));
    });
}

void App::lfs_lock(bool lock) {
    std::string root, rel;
    if (!lfs_where(&root, &rel)) return;
    if (rel.empty()) return notify("No file of the repository in front", 1);
    host_run("", {"git", "lfs", lock ? "lock" : "unlock", rel}, root, [this, rel, lock](int code, const std::string& out, const std::string& err) {
        if (code != 0) return notify(std::string("git lfs ") + (lock ? "lock" : "unlock") + ": " + (err.empty() ? out : err), 1);
        notify((lock ? "Locked " : "Unlocked ") + rel);
    });
}

void App::lfs_show() {
    std::string root, rel;
    if (!lfs_where(&root, &rel)) return;
    host_run("", {"git", "lfs", "ls-files", "--long"}, root, [this, root](int code, const std::string& out, const std::string& err) {
        if (code != 0) return notify("git lfs ls-files: " + (err.empty() ? out : err) + " (is Git LFS installed?)", 1);
        std::vector<LfsFile> files = lfs_ls_files(out);
        host_run("", {"git", "lfs", "locks", "--json"}, root, [this, files = std::move(files)](int c2, const std::string& o2, const std::string& e2) {
            const bool read = c2 == 0;
            docs_open("Git LFS", lfs_markdown(files, read ? lfs_locks(o2) : std::vector<LfsLock>{}, read, read ? std::string() : (e2.empty() ? o2 : e2)));
        });
    });
}

}  // namespace blit
