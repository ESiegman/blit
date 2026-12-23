// Archives as folders, the App's side (tree.cpp lists them; archive.cpp
// reads them). A file of one, opened: taken out to the cache, and opened
// there, read only. One, or a folder or file of one, taken out to a folder
// asked for: here, or on another machine, written there by its agent. The
// archive is read on a worker (another machine's comes over the connection),
// and what it comes to is done back on the main thread.
#include <functional>
#include <map>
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

// A folder's name nothing has yet: "x", or "x 2", "x 3".
std::string folder_free(const std::string& folder) {
    std::string out = folder;
    for (int n = 2; fs_kind(out) != 0 && n < 1000; ++n) out = folder + " " + std::to_string(n);
    return out;
}

// The files of that part of an archive which are in the folder already.
// (Another machine's folders are listed, each once: asked of file by file,
// each would be an answer to wait for.)
std::vector<std::string> clashes(const Archive& a, const std::string& inner, const std::string& dir) {
    std::vector<std::string> out;
    std::map<std::string, std::map<std::string, bool>> listed;  // (what is in a folder, and whether each is a folder)
    auto in = [&](const std::string& folder) -> const std::map<std::string, bool>& {
        const auto [it, fresh] = listed.try_emplace(folder);
        if (fresh)
            for (const FsEntry& e : fs_list(folder)) it->second[e.name] = e.dir;
        return it->second;
    };
    const bool far = is_remote(dir);
    for (const auto& [e, rel] : archive_part(a, inner)) {
        if (e->dir) continue;
        bool there = !far && fs_kind(dir + "/" + rel) == 1;
        if (far) {
            std::string folder = dir;
            for (size_t at = 0;;) {
                const size_t slash = rel.find('/', at);
                const std::string name = rel.substr(at, slash == std::string::npos ? slash : slash - at);
                const auto& names = in(folder);
                const auto it = names.find(name);
                if (it == names.end()) break;
                if (slash == std::string::npos) there = !it->second;
                if (slash == std::string::npos || !it->second) break;
                folder += "/" + name, at = slash + 1;
            }
        }
        if (there) out.push_back(rel);
    }
    return out;
}

}  // namespace

// (On the errand worker, or here where there is none: a build without other machines.)
void ArchiveFeature::errand(std::function<std::function<void()>(std::stop_token)> work) {
    ++errands_;
    std::function<std::function<void()>(std::stop_token)> counted = [this, work = std::move(work)](std::stop_token stop) -> std::function<void()> {
        std::function<void()> then = work(stop);
        return [this, then = std::move(then)] {
            --errands_;
            if (then) then();
            status_.redraw();
        };
    };
    if (tasks_.remote_errand(counted)) return;
    if (std::function<void()> then = counted({})) then();
}

void ArchiveFeature::open_file(const std::string& path) {
    errand([this, path](std::stop_token) -> std::function<void()> {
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
    const std::string base = parent_of(file);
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
    if (!is_remote(folder)) return ask(folder_free(folder));
    errand([ask, folder](std::stop_token) -> std::function<void()> { return [ask, typed = folder_free(folder)] { ask(typed); }; });
}

// Into a folder that has files of the same names: asked first whether they
// are to be replaced.
void ArchiveFeature::extract_run(const std::string& file, const std::string& inner, std::string dir) {
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    status_.notify("Extracting to " + dir + "\xE2\x80\xA6");
    errand([this, file, inner, dir](std::stop_token) -> std::function<void()> {
        std::string why;
        const std::shared_ptr<const Archive> a = archive_open(file, &why);
        const std::vector<std::string> there = a ? clashes(*a, inner, dir) : std::vector<std::string>();
        return [this, a, inner, dir, there, why] {
            if (there.empty() && a) return extract_go(a, inner, dir, {});
            status_.unnotify("Extracting to " + dir + "\xE2\x80\xA6");
            if (!a) return status_.notify("Could not extract to " + dir, 2, why);
            const bool one = there.size() == 1;
            std::string names;
            for (size_t i = 0; i < there.size() && i < 3; ++i) names += (i ? ", " : "") + there[i];
            if (there.size() > 3) names += " and " + std::to_string(there.size() - 3) + " more";
            status_.choose(names + (one ? " is" : " are") + " in " + dir + " already", {one ? "Keep it, extract the rest" : "Keep those, extract the rest", one ? "Replace it" : "Replace them"},
                           [this, a, inner, dir, there](int i) {
                               if (i < 0) return;
                               status_.notify("Extracting to " + dir + "\xE2\x80\xA6");
                               extract_go(a, inner, dir, i == 0 ? std::set<std::string>(there.begin(), there.end()) : std::set<std::string>());
                           });
        };
    });
}

void ArchiveFeature::extract_go(const std::shared_ptr<const Archive>& a, const std::string& inner, const std::string& dir, std::set<std::string> leave) {
    errand([this, a, inner, dir, leave = std::move(leave)](std::stop_token stop) -> std::function<void()> {
        std::string why;
        u32 n = 0;
        bool ok = false;
        if (!is_remote(dir)) {
            ok = archive_extract(*a, inner, dir, &n, &why, leave);
        } else if (archive_fits(*a, inner, &why)) {  // (another machine's folder: written there by its agent)
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(dir, &there, kRemoteWaitMs);
            ok = r != nullptr;
            if (!r) why = remote_error(dir);
            if (ok) ok = r->make_dir(there, true, &why);
            for (const auto& [e, rel] : archive_part(*a, inner)) {
                if (!ok || stop.stop_requested()) break;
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
        return [this, dir, ok, n, why, kept = leave.size()] {
            status_.unnotify("Extracting to " + dir + "\xE2\x80\xA6");
            if (!ok) return status_.notify("Could not extract to " + dir, 2, why);
            status_.notify("Extracted " + std::to_string(n) + (n == 1 ? " file to " : " files to ") + dir + (kept ? " (" + std::to_string(kept) + " there already kept)" : ""));
            panels_.panel_refresh();
        };
    });
}

}  // namespace blit
