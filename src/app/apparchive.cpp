// Archives as folders, the App's side (tree.cpp lists them; archive.cpp
// reads them). A file of one, opened: taken out to the cache, and opened
// there, read only. One, or a folder or file of one, taken out to a folder
// asked for: here, or on another machine, written there by its agent. The
// archive is read on a worker (another machine's comes over the connection),
// and what it comes to is done back on the main thread.
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "apparchive.hpp"
#include "archive.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "tree.hpp"
#include "treehost.hpp"

namespace blit {

namespace {

// Where in the cache an archive's files are taken out to: by the archive's
// path (and its machine), so two of the same name do not meet.
std::string archive_cache(const std::string& file) {
    const size_t h = std::hash<std::string>{}(file);
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016zx", h);
    const size_t slash = file.find_last_of('/');
    return cache_dir() + "/archives/" + hex + "-" + (slash == std::string::npos ? file : file.substr(slash + 1));
}

// A name without what makes it an archive: "x.tar.gz" is "x".
std::string archive_stem(std::string name) {
    for (const char* end : {".tar.gz", ".tar.zst", ".tgz", ".tzst", ".tar", ".zip", ".whl", ".jar", ".pack"}) {
        const std::string_view e = end;
        if (name.size() > e.size()) {
            std::string tail = name.substr(name.size() - e.size());
            for (char& c : tail) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (tail == e) return name.substr(0, name.size() - e.size());
        }
    }
    return name + "-files";
}

}  // namespace

// (`far`: a file or folder of it is on another machine. On the worker for
// those, or here where there is none, a build without other machines; what
// is all on this one waits for nothing there.)
void ArchiveFeature::errand(bool far, std::function<std::function<void()>(std::stop_token)> work) {
    ++errands_;
    std::function<std::function<void()>(std::stop_token)> counted = [this, work = std::move(work)](std::stop_token stop) -> std::function<void()> {
        std::function<void()> then = work(stop);
        return [this, then = std::move(then)] {
            --errands_;
            if (then) then();
            status_.redraw();
        };
    };
    if (tasks_.job_at(far, counted)) return;
    if (std::function<void()> then = counted({})) then();
}

void ArchiveFeature::open_file(const std::string& path) {
    errand(is_remote(path), [this, path](std::stop_token) -> std::function<void()> {
        std::string file, inner, why;
        if (!archive_split(path, &file, &inner)) return [this, path] { status_.notify("Not in an archive: " + path, 2); };
        const std::shared_ptr<const Archive> a = archive_open(file, &why);
        const ArchiveEntry* entry = nullptr;
        if (a)
            for (const ArchiveEntry& e : a->entries)
                if (!e.dir && e.path == inner) entry = &e;
        if (a && !entry) why = "it is not in the archive now";
        std::string bytes;
        if (entry && !archive_take(*a, *entry, &bytes, &why)) entry = nullptr;
        const std::string to = archive_cache(file) + "/" + inner;
        std::string err;
        if (entry && (!fs_mkdirs(parent_of(to), &err) || !fs_write(to, bytes, &err))) why = err, entry = nullptr;
        if (!entry) return [this, inner, why] { status_.notify("Could not take out " + inner, 2, why); };
        return [this, to, path] {
            if (!docs_.open_file(to.c_str(), true)) return;
            docs_.front_doc()->read_only = true;  // (a copy: what is written to it would not reach the archive)
            panels_.panel_focus(false);
            status_.notify("Opened from the archive, read only: " + path);
        };
    });
}

void ArchiveFeature::extract_to(const std::string& path) {
    std::string file, inner;
    const bool in = archive_split(path, &file, &inner) && !inner.empty();  // (the archive itself: all of it)
    if (!in && !is_archive_name(path)) return status_.notify("Not an archive: " + path, 2);
    if (!in) file = path;
    std::string base = parent_of(file);
    for (TreeAddress a; tree_address_read(base, &a);) base = a.scheme == "fw" ? parent_of(a.of) : a.of;  // (one in a commit or an image, only to read: beside that)
    const std::string name = file.substr(file.find_last_of('/') + 1);
    // (All of one: a folder by its name beside it, a new one. Part of one: beside the archive.)
    const std::string what = "Extract " + (in ? inner.substr(inner.find_last_of('/') + 1) : name) + " to";
    auto ask = [this, file, inner, what](const std::string& typed) {
        status_.ask_folder(what, typed, [this, file, inner](const std::string& chose) {
            if (!chose.empty()) extract_run(file, inner, chose);
        });
    };
    if (in) return ask(base + "/");
    const std::string folder = base + "/" + archive_stem(name);
    if (!is_remote(folder)) return ask(archive_folder_free(folder));
    errand(true, [ask, folder](std::stop_token) -> std::function<void()> { return [ask, typed = archive_folder_free(folder)] { ask(typed); }; });
}

// Into a folder that has files of the same names: asked first whether they
// are to be replaced.
void ArchiveFeature::extract_run(const std::string& file, const std::string& inner, std::string dir) {
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    status_.notify("Extracting to " + dir + "\xE2\x80\xA6");
    errand(is_remote(file) || is_remote(dir), [this, file, inner, dir](std::stop_token) -> std::function<void()> {
        std::string why;
        const std::shared_ptr<const Archive> a = archive_open(file, &why);
        const std::vector<std::string> there = a ? archive_clashes(*a, inner, dir) : std::vector<std::string>();
        return [this, a, inner, dir, there, why] {
            if (there.empty() && a) return extract_go(a, inner, dir, {});
            status_.unnotify("Extracting to " + dir + "\xE2\x80\xA6");
            if (!a) return status_.notify("Could not extract to " + dir, 2, why);
            const ArchiveAsk ask = archive_ask(there, dir);
            status_.choose(ask.question, {ask.keep, ask.replace}, [this, a, inner, dir, there](int i) {
                if (i < 0) return;
                status_.notify("Extracting to " + dir + "\xE2\x80\xA6");
                extract_go(a, inner, dir, i == 0 ? std::set<std::string>(there.begin(), there.end()) : std::set<std::string>());
            });
        };
    });
}

void ArchiveFeature::extract_go(const std::shared_ptr<const Archive>& a, const std::string& inner, const std::string& dir, std::set<std::string> leave) {
    errand(is_remote(dir), [this, a, inner, dir, leave = std::move(leave)](std::stop_token stop) -> std::function<void()> {
        std::string why;
        u32 n = 0;
        bool ok = false;
        if (!is_remote(dir)) {
            ok = archive_extract(*a, inner, dir, &n, &why, leave, stop);
        } else if (archive_fits(*a, inner, &why)) {  // (another machine's folder: written there by its agent)
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(dir, &there, kRemoteWaitMs);
            ok = r != nullptr;
            if (!r) why = remote_error(dir);
            if (ok) ok = r->make_dir(there, true, &why);
            for (const auto& [e, rel] : archive_part(*a, inner)) {
                if (ok && stop.stop_requested()) ok = false, why = "stopped";
                if (!ok) break;
                if (leave.contains(rel)) continue;
                const std::string to = there + "/" + rel;
                if (e->dir) {
                    ok = r->make_dir(to, true, &why);
                    continue;
                }
                std::string bytes;
                ok = archive_take(*a, *e, &bytes, &why) && r->make_dir(to.substr(0, to.rfind('/')), true, &why) && r->write(to, std::move(bytes), &why);
                n += ok;
            }
        }
        return [this, dir, ok, n, why, out = archive_left_out(*a, inner), kept = leave.size()] {
            status_.unnotify("Extracting to " + dir + "\xE2\x80\xA6");
            if (!ok) return status_.notify("Could not extract to " + dir, 2, why);
            status_.notify("Extracted " + std::to_string(n) + (n == 1 ? " file to " : " files to ") + dir + (kept ? " (" + std::to_string(kept) + " there already kept)" : "") + (out.empty() ? "" : "; " + out), out.empty() ? 0 : 1);
            panels_.panel_refresh();
        };
    });
}

}  // namespace blit
