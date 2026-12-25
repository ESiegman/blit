// Git LFS (lfs.hpp): a pointer file opened says so (app.cpp's open_path);
// "Fetch the Git LFS file" gets the one in front (and opens it again, as
// what it is: a picture, a dump's waves...), "Fetch the Git LFS files"
// all of them; the file in front locked and unlocked; the files LFS keeps
// and their locks shown.
#include <memory>

#include "applfs.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "lfs.hpp"

namespace blit {

namespace {
std::string leaf_of(const std::string& p) { return std::string(path_base(p)); }
}  // namespace

// The repository and the file in front, relative to it ("" none).
bool LfsFeature::where(std::string* root, std::string* rel) {
    *root = workspace_.git_root();
    if (root->empty()) {
        const std::string* r = workspace_.open_folder();
        if (r) *root = *r;
    }
    if (root->empty()) return status_.notify("Not in a Git repository", 1), false;
    rel->clear();
    if (const std::string full = docs_.front_path(); !full.empty() && full.starts_with(*root + "/")) *rel = full.substr(root->size() + 1);
    return true;
}

void LfsFeature::fetch(bool all) {
    std::string root, rel;
    if (!where(&root, &rel)) return;
    if (!all && rel.empty()) return status_.notify("No file of the repository in front", 1);
    std::vector<std::string> argv = {"git", "lfs", "pull"};
    if (!all) argv.push_back("--include=" + lfs_include(rel));
    status_.notify(all ? std::string("Fetching the Git LFS files\xE2\x80\xA6") : "Fetching " + leaf_of(rel) + "\xE2\x80\xA6");
    const u64 doc = docs_.front_id();
    tasks_.host_run("", std::move(argv), root, [this, root, rel, all, doc](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify("git lfs pull: " + (err.empty() ? out : err), 1);
        if (all) return status_.notify("The Git LFS files are fetched");
        LfsPointer still;
        const std::string full = root + "/" + rel;
        if (lfs_pointer_here(full, &still)) return status_.notify(leaf_of(rel) + " is still a pointer: the LFS server did not give it (git lfs pull said: " + (err.empty() ? out : err) + ")", 1);
        // (Opened again as what it now is.)
        docs_.close_tab(doc);
        docs_.open_file(full.c_str());
        status_.notify("Fetched " + leaf_of(rel));
    });
}

void LfsFeature::lock(bool lock) {
    std::string root, rel;
    if (!where(&root, &rel)) return;
    if (rel.empty()) return status_.notify("No file of the repository in front", 1);
    tasks_.host_run("", {"git", "lfs", lock ? "lock" : "unlock", rel}, root, [this, rel, lock](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(std::string("git lfs ") + (lock ? "lock" : "unlock") + ": " + (err.empty() ? out : err), 1);
        status_.notify((lock ? "Locked " : "Unlocked ") + rel);
    });
}

void LfsFeature::show() {
    std::string root, rel;
    if (!where(&root, &rel)) return;
    tasks_.host_run("", {"git", "lfs", "ls-files", "--long"}, root, [this, root](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify("git lfs ls-files: " + (err.empty() ? out : err) + " (is Git LFS installed?)", 1);
        std::vector<LfsFile> files = lfs_ls_files(out);
        tasks_.host_run("", {"git", "lfs", "locks", "--json"}, root, [this, files = std::move(files)](int c2, const std::string& o2, const std::string& e2) {
            const bool read = c2 == 0;
            panels_.open_page("Git LFS", lfs_markdown(files, read ? lfs_locks(o2) : std::vector<LfsLock>{}, read, read ? std::string() : (e2.empty() ? o2 : e2)));
        });
    });
}

}  // namespace blit
