// More for working on other machines (appremote.cpp has the files there,
// the connections followed, and the saves): the room left on a machine's
// disk, looked at as it connects (df, and quota where there is one), said
// when it runs low; Slurm's interactive allocation, salloc in a terminal
// whose shell is on the node it was given; and files carried between this
// machine and another: dropped onto the tree's folder there (uploaded), or
// "Download…" of the file or folder there that is chosen.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>

#include "app.hpp"
#include "applua.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

namespace {

std::string mb_said(u64 kb) {
    if (kb >= 10ull << 20) return std::to_string(kb >> 20) + " GB";
    if (kb >= 1ull << 20) return std::to_string(kb >> 20) + "." + std::to_string(((kb & ((1ull << 20) - 1)) * 10) >> 20) + " GB";
    return std::to_string(kb >> 10) + " MB";
}

std::string name_of(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }

}  // namespace

// What `df -Pk` and `quota -w` say, for a machine (`host`, for what is
// said): a line for each place whose disk is nearly full (less than 1 GB,
// or 95% or more used) and each quota 90% used or past it.
static std::vector<std::string> room_warnings(const std::string& host, std::string_view df, std::string_view quota) {
    std::vector<std::string> out, seen;
    std::istringstream d{std::string(df)};
    for (std::string line; std::getline(d, line);) {
        std::istringstream w(line);
        std::string fs, size, used, avail, cap, mount;
        if (!(w >> fs >> size >> used >> avail >> cap >> mount) || fs == "Filesystem" || !std::isdigit(static_cast<unsigned char>(avail[0]))) continue;
        if (std::ranges::find(seen, mount) != seen.end()) continue;
        seen.push_back(mount);
        const u64 free_kb = std::strtoull(avail.c_str(), nullptr, 10), size_kb = std::strtoull(size.c_str(), nullptr, 10);
        const int pct = std::atoi(cap.c_str());
        if (size_kb == 0) continue;
        if (free_kb < (1ull << 20) || pct >= 95) out.push_back(host + ": " + mb_said(free_kb) + " left on " + mount + " (" + std::to_string(pct) + "% full)");
    }
    // quota -w: "Disk quotas for user ..." then a heading, then a line a
    // file system: its name, blocks used (a * past the soft limit), quota, limit.
    std::istringstream q{std::string(quota)};
    for (std::string line; std::getline(q, line);) {
        std::istringstream w(line);
        std::string fs, blocks, soft, hard;
        if (!(w >> fs >> blocks >> soft >> hard) || fs == "Filesystem" || fs == "Disk" || !std::isdigit(static_cast<unsigned char>(blocks[0]))) continue;
        const bool past = blocks.back() == '*';
        const u64 used_kb = std::strtoull(blocks.c_str(), nullptr, 10), soft_kb = std::strtoull(soft.c_str(), nullptr, 10), hard_kb = std::strtoull(hard.c_str(), nullptr, 10);
        const u64 limit = soft_kb ? soft_kb : hard_kb;
        if (!limit) continue;
        if (past || used_kb * 10 >= limit * 9)
            out.push_back(host + ": " + mb_said(used_kb) + " of the quota's " + mb_said(limit) + " used on " + fs + (past ? " (past it)" : ""));
    }
    return out;
}

// Looked at on a worker as the connection comes up (once for each time it
// does), the project's folder there and home; said on the bottom line, as
// a warning, only when something is low.
void App::remote_room_check(const std::string& host) {
    std::string root = build_root(), h, there;
    if (!split_remote(root, &h, &there) || h != host) root = remote_prefix(host) + "/";
    const char* fake = SDL_getenv("BLIT_FAKE_DF");  // (the tests': what df says, as a file here)
    // (A thread of its own, not an errand: nothing waits for it, and what
    // else is asked of the machine as it connects is not held up by it.)
    copy_threads_.emplace_back([this, root, host, fake_df = std::string(fake ? fake : "")](std::stop_token) {
        std::string df, quota;
        if (!fake_df.empty()) fs_read(fake_df, &df);
        else fs_run(root, "df -Pk . \"$HOME\" /tmp 2>/dev/null", &df, 15000);
        if (fake_df.empty()) fs_run(root, "command -v quota >/dev/null 2>&1 && quota -w 2>/dev/null", &quota, 15000);
        std::vector<std::string> said = room_warnings(host, df, quota);
        if (said.empty()) return;
        {
            std::lock_guard lock(later_mu_);
            later_.push_back([this, said = std::move(said)] {
                for (const std::string& s : said) {
                    notify(s, 1);
                    room_said_.push_back(s);
                }
            });
        }
        post_wake(Wake::kRemote);
    });
}

// ---------------------------------------------------------------- Slurm: salloc

// "Slurm: An interactive allocation…": salloc with the options typed (the
// last ones again, at first slurm.salloc's), in a terminal on the project's
// machine, its shell then started on the node given (srun --pty), where it
// waits in the queue meanwhile; the allocation ends with that shell.
void App::slurm_salloc() {
    static std::string last;
    if (last.empty()) last = cfg_.slurm_salloc;
    const std::string root = build_root();
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    find_choose(kFindInput, std::string("salloc options") + (remote ? " on " + host : std::string()), last, [this, root](const std::string& typed) {
        last = typed;
        const std::string cmd = "salloc " + typed + " srun --pty \"${SHELL:-/bin/sh}\" -l";
        term_open(root, cmd, "salloc");
    });
}

// ---------------------------------------------------------------- files carried

// A file or folder dropped from this machine onto the side panel's tree,
// over a folder on another machine (or a file in it): copied there.
bool App::remote_drop(const std::string& file, float x, float y) {
    const std::string dir = panel_folder_at(x, y);
    if (dir.empty() || !is_remote(dir) || is_remote(file)) return false;
    remote_upload(file, dir);
    return true;
}

// A file here (or a folder, and all under it) copied into a folder on
// another machine, on a thread; said when done, and the tree read again.
void App::remote_upload(const std::string& from, const std::string& dir) {
    ++copies_;
    notify("Copying " + name_of(from) + " to " + dir + "\xE2\x80\xA6");
    copy_threads_.emplace_back([this, from, dir](std::stop_token stop) {
        std::string why;
        size_t files = 0;
        bool ok = true;
        auto one = [&](const std::string& src, const std::string& to) {
            std::string bytes;
            if (!fs_read_whole(src, &bytes, &why, 4ull << 30, stop) || !fs_mkdirs(parent_of(to), &why) || !fs_write(to, bytes, &why)) return ok = false;
            ++files;
            return true;
        };
        const std::string base = name_of(from), top = dir + "/" + base;
        std::error_code ec;
        if (std::filesystem::is_directory(from, ec)) {
            for (auto it = std::filesystem::recursive_directory_iterator(from, ec); ok && !stop.stop_requested() && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                if (!it->is_regular_file(ec)) continue;
                const std::string rel = std::filesystem::relative(it->path(), from, ec).string();
                one(it->path().string(), top + "/" + rel);
            }
        } else {
            one(from, top);
        }
        {
            std::lock_guard lock(copy_mu_);
            if (ok) copy_said_.emplace_back("Copied " + base + " to " + dir + (files > 1 ? " (" + std::to_string(files) + " files)" : ""), kInfo);
            else if (!stop.stop_requested()) copy_said_.emplace_back("Could not copy " + base + " to " + dir + ": " + why, kError);
        }
        --copies_;
        post_wake(Wake::kRemote);
    });
}

// "Download…": the file or folder there chosen in the tree (or the file in
// front), copied into a folder here (Downloads, or as typed).
void App::remote_download() {
    std::string from;
    if (panel_has_keyboard()) from = panel_selected();
    if (from.empty() || !is_remote(from)) from = pane_->doc->ed.path;
    if (from.empty() || !is_remote(from)) return notify("Choose a file or folder on another machine in the tree, or open one");
    const char* home = SDL_getenv("HOME");
    const std::string h = home && *home ? home : "/tmp";
    const std::string dest = fs_kind(h + "/Downloads") == 2 ? h + "/Downloads" : h;
    find_choose(kFindInput, "Download " + name_of(from) + " into", dest, [this, from](const std::string& typed) {
        if (typed.empty()) return;
        std::string to = typed;
        if (to.starts_with("~/") && SDL_getenv("HOME")) to = std::string(SDL_getenv("HOME")) + to.substr(1);
        ++copies_;
        copy_threads_.emplace_back([this, from, to](std::stop_token stop) {
            std::string why;
            size_t files = 0;
            bool ok = true;
            const std::string base = name_of(from);
            // (A folder there: walked, a listing at a time.)
            std::vector<std::pair<std::string, std::string>> todo = {{from, to + "/" + base}};
            while (ok && !todo.empty() && !stop.stop_requested()) {
                auto [src, dst] = todo.back();
                todo.pop_back();
                if (fs_kind(src) == 2) {
                    if (!fs_mkdirs(dst, &why)) ok = false;
                    for (const FsEntry& e : fs_list(src)) todo.push_back({src + "/" + e.name, dst + "/" + e.name});
                    continue;
                }
                std::string bytes;
                if (!fs_read_whole(src, &bytes, &why, 4ull << 30, stop) || !fs_mkdirs(parent_of(dst), &why) || !fs_write(dst, bytes, &why)) ok = false;
                else ++files;
            }
            {
                std::lock_guard lock(copy_mu_);
                if (ok) copy_said_.emplace_back("Downloaded " + base + " into " + to + (files > 1 ? " (" + std::to_string(files) + " files)" : ""), kInfo);
                else if (!stop.stop_requested()) copy_said_.emplace_back("Could not download " + base + ": " + why, kError);
            }
            --copies_;
            post_wake(Wake::kRemote);
        });
    });
}

}  // namespace blit
