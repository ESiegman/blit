// More for working on other machines (appremote.cpp has the files there,
// the connections followed, and the saves): the room left on a machine's
// disk, looked at as it connects (df, and quota where there is one), said
// when it runs low; Slurm's interactive allocation, salloc in a terminal
// whose shell is on the node it was given; a running job's node opened as a
// machine of its own (slurm://JOB@LOGIN); and files carried between this
// machine and another: dropped onto the tree's folder there (uploaded), or
// "Download…" of the file or folder there that is chosen.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <sstream>

#include "appremote.hpp"
#include "carry.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "jobnodes.hpp"
#include "mainqueue.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "treehost.hpp"
#include "wake.hpp"
#include "windowshost.hpp"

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
void RemoteFeature::room_check(const std::string& host) {
    std::string root = workspace_.build_root(), h, there;
    if (!split_remote(root, &h, &there) || h != host) root = remote_prefix(host) + "/";
    const char* fake = SDL_getenv("BLIT_FAKE_DF");  // (the tests': what df says, as a file here)
    // (A thread of its own, not an errand: nothing waits for it, and what
    // else is asked of the machine as it connects is not held up by it.)
    session_.copy_thread([this, root, host, fake_df = std::string(fake ? fake : "")](std::stop_token stop) {
        std::string df, quota;
        if (!fake_df.empty()) fs_read(fake_df, &df);
        else fs_run(root, "df -Pk . \"$HOME\" /tmp 2>/dev/null", &df, 15000);
        if (fake_df.empty()) fs_run(root, "command -v quota >/dev/null 2>&1 && quota -w 2>/dev/null", &quota, 15000);
        std::vector<std::string> said = room_warnings(host, df, quota);
        if (said.empty() || stop.stop_requested()) return;
        tasks_.main_queue().post([this, said = std::move(said)] {
            for (const std::string& s : said) {
                status_.notify(s, 1);
                room_said_.push_back(s);
            }
        });
    });
}

// ---------------------------------------------------------------- Slurm: salloc

// "Slurm: An interactive allocation…": salloc with the options typed (the
// last ones again, at first slurm.salloc's), in a terminal on the project's
// machine, its shell then started on the node given (srun --pty), where it
// waits in the queue meanwhile; the allocation ends with that shell.
void RemoteFeature::salloc() {
    static std::string last;
    if (last.empty()) last = workspace_.config().slurm_salloc;
    const std::string root = workspace_.build_root();
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    status_.ask(std::string("salloc options") + (remote ? " on " + hop_label(host) : std::string()), last, [this, root](const std::string& typed) {
        last = typed;
        const std::string cmd = "salloc " + typed + " srun --pty \"${SHELL:-/bin/sh}\" -l";
        terms_.term_open(root, cmd, "salloc");
    });
}

// ---------------------------------------------------------------- a job's node

// "Open a job's node…": the user's running batch jobs on the machine of the
// tab in front (or the folder's), a row a node (jobnodes.hpp), and the folder
// opened on the one chosen, reached through that machine: slurm://48211@login/...
std::string RemoteFeature::machine_in_front(std::string* there) const {
    std::string at, host;
    if (const Doc* d = docs_.front_doc()) at = d->term ? TermTabs::folder(*d->term) : d->ed.path.empty() ? std::string() : parent_of(d->ed.path);
    const std::string* root = workspace_.open_folder();
    if (root && (!is_remote(at) || at.starts_with(*root))) at = *root;
    if (!split_remote(at, &host, there)) host.clear(), *there = at;
    return host;
}

void RemoteFeature::job_node() {
    std::string there, host = machine_in_front(&there);
    // (On a job's node already: the machine it was reached from.)
    for (const HopKind* k = hop_kind(host); k && k->job; k = hop_kind(host)) host = hop_machine(host);
    static const std::string looking = "Looking for the jobs running\xE2\x80\xA6";
    status_.notify(looking);
    tasks_.host_run(host, {"/bin/sh", "-c", job_nodes_script()}, {}, [this, host, there](int code, const std::string& out, const std::string& err) {
        status_.unnotify(looking);
        const std::string where = machine_name(host);
        const JobNodes jobs = job_nodes_read(out);
        if (jobs.nodes.empty()) {
            if (code != 0 && jobs.asked.empty()) return status_.notify("The jobs on " + where + " could not be listed: " + err.substr(0, err.find('\n')), kError);
            if (jobs.asked.empty()) return status_.notify("No batch system (" + job_systems() + ") is on " + where, kWarn);
            return status_.notify(jobs.why.empty() ? "No job of yours is running on " + where : "The jobs on " + where + " could not be listed: " + jobs.why, kWarn);
        }
        std::vector<std::string> rows, notes, paths;
        u32 ids = 0, names = 0;  // (each a column)
        for (const JobNode& j : jobs.nodes) ids = std::max(ids, width_of(j.id)), names = std::max(names, width_of(j.name));
        for (const JobNode& j : jobs.nodes) {
            rows.push_back(j.id + std::string(ids - width_of(j.id) + 2, ' ') + j.name + std::string(names - width_of(j.name) + 2, ' ') + j.node);
            notes.push_back(j.note);
            paths.push_back(j.at + (host.empty() ? "" : "@" + host) + (there.empty() ? "/" : there));
        }
        status_.choose("Open the node of a job on " + where, std::move(rows), [this, paths](int i) {
            if (i >= 0 && static_cast<size_t>(i) < paths.size()) session_.open_project(paths[static_cast<size_t>(i)]);
        });
        status_.find_notes(std::move(notes));
    });
}

// ---------------------------------------------------------------- a distribution in WSL

// "Open a WSL distribution…": those of the Windows machine of the tab in
// front (or the folder's; else of a Windows machine blit has been on), a row
// each, opened at its user's home, and a second row for the folder in front,
// which it has under /mnt: wsl://Ubuntu@box/home/me, reached through box.
void RemoteFeature::wsl_open() {
    std::string there, host = machine_in_front(&there);
    // (In a distribution already: the machine it is on.)
    if (const HopKind* k = hop_kind(host); k && k->windows) host = hop_machine(host), there.clear();
    if (!host.empty()) return wsl_list(host, there);
    const std::vector<std::string> hosts = windows_hosts();
    if (hosts.empty()) return status_.notify("A WSL distribution is opened through its Windows machine: open a folder there first (ssh://BOX/C:/Users/me)", kWarn);
    if (hosts.size() == 1) return wsl_list(hosts[0], {});
    status_.choose("The Windows machine whose WSL distribution to open", hosts, [this, hosts](int i) {
        if (i >= 0 && static_cast<size_t>(i) < hosts.size()) wsl_list(hosts[static_cast<size_t>(i)], {});
    });
}

void RemoteFeature::wsl_list(const std::string& host, const std::string& there) {
    status_.notify("Looking for the WSL distributions on " + machine_name(host) + "\xE2\x80\xA6");
    tasks_.host_run(host, {"wsl.exe", "--list", "--verbose"}, {}, [this, host, there](int, const std::string& out, const std::string& err) {
        const std::string where = machine_name(host);
        const std::vector<WslDistro> all = wsl_list_parse(out);
        if (all.empty()) {
            if (!windows_system(remote_system(remote_path(host, "/")))) {
                const bool up = !remote_system(remote_path(host, "/")).empty();
                return status_.notify(up ? where + " is not a Windows machine: WSL is Windows's" : "The WSL distributions on " + where + " could not be listed: " + err.substr(0, err.find('\n')), kWarn);
            }
            if (err.contains("cannot find")) return status_.notify("WSL is not installed on " + where + " (wsl --install, in a terminal there)", kWarn);
            return status_.notify("No WSL distribution is installed on " + where + " (wsl --install -d Ubuntu, in a terminal there)", kWarn);
        }
        // (The folder in front, but not a home or a drive whole: the distribution's own home is the row above it.)
        const std::string mounted = std::ranges::count(there, '/') > 2 && there != "/~" ? wsl_mounted(there) : std::string();
        std::vector<std::string> rows, notes;
        std::vector<std::pair<std::string, std::string>> to;  // (the machine it is to blit, and the folder: "", its home)
        for (const WslDistro& d : all) {
            const std::string at = "wsl:" + d.name + "@" + host;
            rows.push_back(d.name);
            notes.push_back(d.state + ", WSL " + std::to_string(d.version) + (d.usual ? ", the default" : ""));
            to.emplace_back(at, "");
            if (mounted.empty()) continue;
            rows.push_back(d.name + "  " + mounted);
            notes.push_back("the folder in front");
            to.emplace_back(at, mounted);
        }
        status_.choose("Open a WSL distribution on " + where, std::move(rows), [this, to](int i) {
            if (i < 0 || static_cast<size_t>(i) >= to.size()) return;
            const auto& [at, folder] = to[static_cast<size_t>(i)];
            if (!folder.empty()) {
                session_.open_project(remote_path(at, folder));
                return;
            }
            status_.notify("Connecting to " + machine_name(at) + "\xE2\x80\xA6");
            tasks_.host_run(at, {"/bin/sh", "-c", "cd && pwd"}, {}, [this, at](int home_code, const std::string& home, const std::string& why) {
                if (home_code != 0 || !home.starts_with('/')) return status_.notify("Could not open " + machine_name(at) + ": " + why.substr(0, why.find('\n')), kError);
                session_.open_project(remote_path(at, home.substr(0, home.find('\n'))));
            });
        });
        status_.find_notes(std::move(notes));
    });
}

// ---------------------------------------------------------------- files carried

// A file or folder dropped from this machine onto the side panel's tree,
// over a folder on another machine (or a file in it): copied there.
bool RemoteFeature::drop(const std::string& file, float x, float y) {
    const std::string dir = layout_.panel_folder_at(x, y);
    if (dir.empty() || !is_remote(dir) || is_remote(file)) return false;
    upload(file, dir);
    return true;
}

// A file or folder carried into `dir` (one of the two is on another
// machine), on a thread. Where one of that name is there already, whether
// to keep both or to replace it is asked first.
void RemoteFeature::carry_into(const std::string& from, const std::string& dir) {
    ++copies_;
    session_.copy_thread([this, from, dir](std::stop_token stop) {
        const std::string base = name_of(from);
        std::string why;
        int from_kind = 0, kind = 0;
        if (!carry_there(from, &from_kind, &why, stop) || !carry_there(dir + "/" + base, &kind, &why, stop)) return carried(false, "Could not copy " + base + " to " + dir + ": " + why, stop);
        if (!kind) return carry_as(from, dir, base, stop);
        const std::string free = carry_free(dir, base, from_kind == 2, &why, stop);
        if (free.empty()) return carried(false, "Could not copy " + base + " to " + dir + ": " + why, stop);
        --copies_;  // (nothing under way until it is answered)
        tasks_.main_queue().post([this, from, dir, base, free, both = from_kind == 2 && kind == 2, same = from_kind == kind] {
            std::vector<std::string> rows = {"Keep both: copy it as " + free};
            if (same) rows.push_back(both ? "Copy into it, replacing its files of the same names" : "Replace it");
            status_.choose(base + " is already in " + tree_shown(dir), std::move(rows), [this, from, dir, base, free](int i) {
                if (i < 0) return;
                ++copies_;
                session_.copy_thread([this, from, dir, as = i == 0 ? free : base](std::stop_token go) { carry_as(from, dir, as, go); });
            });
        });
    });
}

// (On a thread: `as`, its name there.)
void RemoteFeature::carry_as(const std::string& from, const std::string& dir, const std::string& as, std::stop_token stop) {
    const std::string base = name_of(from);
    std::string why;
    Carried done;
    if (!carry(from, dir + "/" + as, &done, &why, stop)) return carried(false, "Could not copy " + base + " to " + dir + ": " + why + (done.files ? " (" + std::to_string(done.files) + " files copied before it)" : ""), stop);
    std::string said = (is_remote(from) ? "Downloaded " + base + " into " : "Copied " + base + " to ") + dir + (as == base ? "" : " as " + as);
    if (done.files != 1) said += " (" + std::to_string(done.files) + " files)";
    if (done.left_out) said += "; left out: " + std::to_string(done.left_out) + (done.left_out == 1 ? " link to a folder, or special file" : " links to folders, or special files");
    carried(true, said, stop);
}

void RemoteFeature::carried(bool ok, const std::string& said, const std::stop_token& stop) {
    if (ok || !stop.stop_requested()) {
        std::lock_guard lock(copy_mu_);
        copy_said_.emplace_back(said, ok ? kInfo : kError);
    }
    --copies_;
    post_wake(Wake::kRemote);
}

// A file here (or a folder, and all under it) copied into a folder on
// another machine; said when done, and the tree read again.
void RemoteFeature::upload(const std::string& from, const std::string& dir) {
    status_.notify("Copying " + name_of(from) + " to " + dir + "\xE2\x80\xA6");
    carry_into(from, dir);
}

// "Download…": the file or folder there chosen in the tree (or the file in
// front), copied into a folder here (Downloads, or as typed).
void RemoteFeature::download() {
    std::string from;
    from = layout_.panel_chosen();
    if (from.empty() || !is_remote(from)) from = docs_.front_doc()->ed.path;
    if (from.empty() || !is_remote(from)) return status_.notify("Choose a file or folder on another machine in the tree, or open one");
    const char* home = SDL_getenv("HOME");
    const std::string h = home && *home ? home : "/tmp";
    const std::string dest = fs_kind(h + "/Downloads") == 2 ? h + "/Downloads" : h;
    status_.ask("Download " + name_of(from) + " into", dest, [this, from](const std::string& typed) {
        if (typed.empty()) return;
        std::string to = typed;
        if (to.starts_with("~/") && SDL_getenv("HOME")) to = std::string(SDL_getenv("HOME")) + to.substr(1);
        while (to.size() > 1 && to.ends_with('/')) to.pop_back();
        carry_into(from, to);
    });
}

}  // namespace blit
