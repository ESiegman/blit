// Archives as folders, the App's side (tree.cpp lists them; archive.cpp
// reads them). A file of one, opened: taken out to the cache, and opened
// there, read only. One, or a folder or file of one, taken out to a folder
// asked for: here, or on another machine, written there by its agent. The
// archive is read on a worker (another machine's comes over the connection),
// and what it comes to is done back on the main thread.
#include <functional>
#include <memory>
#include <string>

#include "app.hpp"
#include "archive.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "tree.hpp"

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

// (On the errand worker, or here where there is none: a build without other machines.)
void App::archive_errand(RemoteErrand work) {
    ++archive_errands_;
    RemoteErrand counted = [this, work = std::move(work)](std::stop_token stop) -> std::function<void()> {
        std::function<void()> then = work(stop);
        return [this, then = std::move(then)] {
            --archive_errands_;
            if (then) then();
            dirty_ = true;
        };
    };
    if (remote_) return remote_errand(std::move(counted));
    if (std::function<void()> then = counted({})) then();
}

void App::archive_open_file(const std::string& path) {
    archive_errand([this, path](std::stop_token) -> std::function<void()> {
        std::string file, inner, why;
        if (!archive_split(path, &file, &inner)) return [this, path] { notify("Not in an archive: " + path, 2); };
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
        if (!entry) return [this, inner, why] { notify("Could not take out " + inner, 2, why); };
        return [this, to, path] {
            if (!open_path(to.c_str(), true)) return;
            pane_->doc->read_only = true;  // (a copy: what is written to it would not reach the archive)
            panel_focus(false);
            notify("Opened from the archive, read only: " + path);
        };
    });
}

void App::archive_extract_to(const std::string& path) {
    std::string file, inner;
    const bool in = archive_split(path, &file, &inner) && !inner.empty();  // (the archive itself: all of it)
    if (!in && !is_archive_name(path)) return notify("Not an archive: " + path, 2);
    if (!in) file = path;
    const std::string base = parent_of(file);
    const std::string name = file.substr(file.find_last_of('/') + 1);
    // (All of one: a folder by its name beside it. Part of one: beside the archive.)
    const std::string typed = in ? base + "/" : base + "/" + archive_stem(name);
    find_choose(kFindFolder, "Extract " + (in ? inner.substr(inner.find_last_of('/') + 1) : name) + " to", typed,
                [this, file, inner](const std::string& chose) {
                    if (!chose.empty()) archive_extract_run(file, inner, chose);
                });
}

void App::archive_extract_run(const std::string& file, const std::string& inner, std::string dir) {
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    notify("Extracting to " + dir + "\xE2\x80\xA6");
    archive_errand([this, file, inner, dir](std::stop_token stop) -> std::function<void()> {
        std::string why;
        u32 n = 0;
        bool ok = false;
        const std::shared_ptr<const Archive> a = archive_open(file, &why);
        if (a && !is_remote(dir)) {
            ok = archive_extract(*a, inner, dir, &n, &why);
        } else if (a) {  // (another machine's folder: written there by its agent)
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(dir, &there, kRemoteWaitMs);
            ok = r != nullptr;
            if (!r) why = remote_error(dir);
            if (ok) ok = r->make_dir(there, true, &why);
            for (const auto& [e, rel] : archive_part(*a, inner)) {
                if (!ok || stop.stop_requested()) break;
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
        return [this, dir, ok, n, why] {
            unnotify("Extracting to " + dir + "\xE2\x80\xA6");
            if (!ok) return notify("Could not extract to " + dir, 2, why);
            notify("Extracted " + std::to_string(n) + (n == 1 ? " file to " : " files to ") + dir);
            panel_refresh();
        };
    });
}

}  // namespace blit
