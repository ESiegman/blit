// More for working on other machines (appremote.cpp has the files there,
// the connections followed, and the saves): the room left on a machine's
// disk, looked at as it connects (df, and quota where there is one), said
// when it runs low; Slurm's interactive allocation, salloc in a terminal
// whose shell is on the node it was given; the one list of the machines there
// are to open (machines.hpp); and files carried between this
// machine and another: dropped onto the tree's folder there (uploaded), or
// "Download…" of the file or folder there that is chosen.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <utility>

#include "amount.hpp"
#include "appremote.hpp"
#include "carry.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "findbox.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "machines.hpp"
#include "mainqueue.hpp"
#include "missing.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "treehost.hpp"
#include "wake.hpp"
#include "windowshost.hpp"

namespace blit {

namespace {

std::string name_of(const std::string& path) { return std::string(path_base(path)); }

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
        if (size_kb == 0 || fs == "devfs") continue;  // (a Mac's /dev always has no room left)
        if (free_kb < (1ull << 20) || pct >= 95) out.push_back(host + ": " + size_text(free_kb * 1024) + " left on " + mount + " (" + std::to_string(pct) + "% full)");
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
            out.push_back(host + ": " + size_text(used_kb * 1024) + " of the quota's " + size_text(limit * 1024) + " used on " + fs + (past ? " (past it)" : ""));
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

// ---------------------------------------------------------------- the list of machines

// The machine of the tab in front (or the folder's), and the folder on it.
std::string RemoteFeature::machine_in_front(std::string* there) const {
    std::string at, host;
    if (const Doc* d = docs_.front_doc()) at = d->term ? TermTabs::folder(*d->term) : d->ed.path.empty() ? std::string() : parent_of(d->ed.path);
    const std::string* root = workspace_.open_folder();
    if (root && (!is_remote(at) || at.starts_with(*root))) at = *root;
    if (!split_remote(at, &host, there)) host.clear(), *there = at;
    return host;
}

// "Open a machine…", "Connect to a server…", "Open a container…", "Open a
// job's node…" and "Open a WSL distribution…": one list (machines.hpp), each
// at its kind. ssh's hosts are known at once; what each other kind's own
// program lists is asked of each machine at the same time, and its rows come
// as it answers, under a heading for each group and machine.
struct RemoteFeature::Machines {
    struct Section {
        MachineGroup group;
        std::string on;
        size_t waiting = 0;  // (programs asked that have not answered)
        std::map<size_t, std::vector<KnownMachine>> found{};  // by the place of the program that listed them, whichever answers first
    };
    struct Row {
        std::string host, folder;
        enum Does : u8 { kGo, kAddress, kDistributions } does = kGo;  // (kAddress: host is one, as typed; kDistributions: it is a Windows machine, to be asked for its own)
        bool operator==(const Row&) const = default;
    };
    MachineGroup first = MachineGroup::kServers;
    bool typed_first = false;  // what is typed is a server's name, whatever else has it
    std::vector<Section> sections;
    std::map<size_t, MachinesAsked> asked;  // (by place too)
    size_t places = 0;
    std::string none;  // why `first` has none, where nothing was asked
    std::string typed;
    std::vector<Row> rows;  // (by item; a heading's: empty)
    std::vector<std::stop_source> looks;

    Section& section(MachineGroup group, const std::string& on) {
        for (Section& s : sections)
            if (s.group == group && s.on == on) return s;
        return sections.emplace_back(Section{.group = group, .on = on});
    }
    bool waiting(MachineGroup group) const {
        return std::ranges::any_of(sections, [&](const Section& s) { return s.group == group && s.waiting; });
    }
    // Whether the section to come first, that of the machine in front, is not all in.
    bool waiting_first() const {
        const auto s = std::ranges::find(sections, first, &Section::group);
        return s != sections.end() && s->waiting;
    }
    std::vector<MachinesAsked> answers() const {
        std::vector<MachinesAsked> out;
        for (const auto& [place, a] : asked) out.push_back(a);
        return out;
    }
    size_t found(MachineGroup group) const {
        size_t n = 0;
        for (const Section& s : sections)
            if (s.group == group)
                for (const auto& [place, v] : s.found) n += v.size();
        return n;
    }
};

void RemoteFeature::machines_open(std::optional<MachineGroup> at) { machines_list(at, {}); }

void RemoteFeature::machines_list(std::optional<MachineGroup> at, const std::string& wsl_of) {
    const auto m = std::make_shared<Machines>();
    m->first = at.value_or(MachineGroup::kServers);
    m->typed_first = at == MachineGroup::kServers;

    std::vector<std::string> named = ssh_hosts();
    for (const auto& [name, h] : workspace_.config().remote_hosts) named.push_back(name);
    std::vector<std::string> connected;
    for (const std::shared_ptr<Remote>& r : Remote::all()) {
        if (hop_host(r->host())) continue;
        named.push_back(r->host());
        if (r->state() == Remote::kReady) connected.push_back(r->host());
    }
    m->section(MachineGroup::kServers, {}).found[0] = server_machines(workspace_.recent_remote_folders(), named);

    // The machines asked: the one in front, with the one it is reached from
    // (a job's node is asked for its containers alone), this one, and those
    // connected.
    std::string there;
    const std::string front = machine_in_front(&there);
    std::vector<std::string> on;
    const auto add = [&](const std::string& host) {
        if (std::ranges::find(on, host) == on.end()) on.push_back(host);
    };
    std::string base = front;
    for (const HopKind* k = hop_kind(base); k; k = hop_kind(base)) {
        if (k->job) add(base);
        base = hop_machine(base);
    }
    const HopKind* const in_front = hop_kind(front);
    const bool on_job = in_front && in_front->job;
    if (!wsl_of.empty()) add(wsl_of);
    add(base);
    add({});
    for (const std::string& h : connected) add(h);
    const std::vector<std::string> windows = windows_hosts();
    const auto is_windows = [&](const std::string& h) { return !h.empty() && !hop_host(h) && (std::ranges::find(windows, h) != windows.end() || windows_system(remote_system(remote_path(h, "/")))); };
    const bool wsl = m->first == MachineGroup::kWsl;
    if (wsl && !std::ranges::any_of(on, is_windows) && wsl_of.empty()) {
        if (windows.size() == 1) add(windows[0]);  // (the one there is: connected to for its distributions)
        else if (!base.empty() && !remote_system(remote_path(base, "/")).empty()) m->none = machine_name(base) + " is not a Windows machine: WSL is Windows's";
        else if (windows.empty()) m->none = "A WSL distribution is opened through its Windows machine: open a folder there first (ssh://BOX/C:/Users/me)";
    }

    machines_ = m;
    for (const std::string& host : on) {
        const HopKind* const node = hop_kind(host);
        const bool box = is_windows(host) || host == wsl_of;
        for (const HopKind& k : hop_kinds()) {
            if (k.windows != (box && !host.empty()) || (node && k.group != MachineGroup::kContainers)) continue;
            // (A job's nodes have the files of the machine it was sent from.)
            const bool same = host == front || (k.job && on_job && host == base);
            machines_ask(m, k, host, same ? there : std::string());
        }
    }
    // (The Windows machines blit has been to, not asked unless they are chosen: each would be connected to.)
    for (const std::string& h : windows)
        if (std::ranges::find(on, h) == on.end()) m->section(MachineGroup::kWsl, {}).found[0].push_back({h, {}, h, "Windows machine: look for its distributions"});

    input_.find_live_items("Open a machine", [this, m](const std::string& typed) {
        m->typed = typed;
        machines_ = m;
        machines_show(m);
    }, [this, m](int i) { machines_chosen(m, i); });
    status_.choose_typed([this](const std::string& typed) -> std::string {
        const std::string address = machine_address(typed);
        if (address.empty()) return "Type a host (me@box), or an address (docker://NAME, k8s://POD)";
        input_.find_box_typed(FindBox::kFindFolder, address);
        return {};
    });
    status_.choose_dropped([this, m] {
        for (std::stop_source& s : m->looks) s.request_stop();
        if (machines_ == m) machines_.reset();
    });
}

// A kind's machines on one machine asked for, on a worker.
void RemoteFeature::machines_ask(const std::shared_ptr<Machines>& m, const HopKind& kind, const std::string& on, const std::string& there) {
    ++m->section(kind.group, on).waiting;
    const size_t place = ++m->places;
    m->looks.push_back(tasks_.job([this, m, place, k = &kind, on, there](const std::stop_token& stop) -> std::function<void()> {
        std::string out, err, why;
        int code = 0;
        MachinesFound f;
        if (engine_capture(on, hop_list(*k, there, true), {}, 30'000, stop, &out, &err, &code, &why)) f = machines_read(*k, on, there, code, out, err);
        else f.why = why.empty() ? std::string("it gave no list") : why.substr(0, why.find('\n'));
        return [this, m, place, k, on, f = std::move(f)]() mutable {
            if (machines_ != m) return;  // (closed since, or another opened)
            Machines::Section& s = m->section(k->group, on);
            --s.waiting;
            m->asked[place] = {k, machine_name(on), f.missing, f.machines.size(), f.why};
            s.found[place] = std::move(f.machines);
            machines_show(m);
        };
    }));
}

// The list's rows as they are now, the one it is on kept as others come.
void RemoteFeature::machines_show(const std::shared_ptr<Machines>& m) {
    using Row = Machines::Row;
    const std::string address = machine_address(m->typed);
    const FindBox& box = input_.find_state();
    if (!status_.find_open() || box.mode != FindBox::kFindPick) return;  // (under a question of ssh's: shown with the next that comes)
    const bool looking = m->waiting_first() || (m->waiting(m->first) && !m->found(m->first));
    if (looking && m->typed.empty()) return input_.find_wait("Looking for " + str_lower(machine_heading(m->first, {})) + "\xE2\x80\xA6");  // (Enter would otherwise take another kind's first row)
    Row was;
    if (box.sel > 0 && box.sel < box.entries.size() && box.entries[box.sel].index < m->rows.size()) was = m->rows[box.entries[box.sel].index];

    m->rows.clear();
    std::vector<std::string> items, notes;
    std::vector<bool> heads;
    const auto row = [&](std::string text, std::string note, Row r, bool head = false) {
        items.push_back(std::move(text));
        notes.push_back(std::move(note));
        heads.push_back(head);
        m->rows.push_back(std::move(r));
    };
    // (What is typed, as an address: it goes unless it could be a few letters of a row's.)
    if (!address.empty() && (m->typed_first || m->typed.find_first_of("@/") != std::string::npos)) {
        const std::string name(str_trim(m->typed, " \t"));
        if (std::ranges::none_of(m->sections, [&](const Machines::Section& s) { return std::ranges::any_of(s.found, [&](const auto& v) { return std::ranges::contains(v.second, name, &KnownMachine::name); }); }))
            row(name, "as typed: " + std::string(hop_scheme(address) ? hop_scheme(address)->what : "ssh"), {address, {}, Row::kAddress});
    }
    std::vector<const Machines::Section*> order;
    for (const Machines::Section& s : m->sections) order.push_back(&s);
    std::ranges::stable_sort(order, {}, [&](const Machines::Section* s) { return s->group == m->first ? -1 : static_cast<int>(s->group); });
    const bool others = std::ranges::any_of(m->sections, [](const Machines::Section& s) { return !s.on.empty(); });
    for (const Machines::Section* s : order) {
        // (Those its programs could not list, for a reason of their own: said under its rows.)
        std::vector<std::string> unlisted;
        for (const auto& [place, a] : m->asked)
            if (a.kind->group == s->group && a.on == machine_name(s->on))
                if (std::string why = machines_unlisted(a); !why.empty()) unlisted.push_back(std::move(why));
        if (unlisted.empty() && std::ranges::all_of(s->found, [](const auto& v) { return v.second.empty(); })) continue;
        const bool server = s->group == MachineGroup::kServers, unasked = s->group == MachineGroup::kWsl && s->on.empty();
        row(machine_heading(s->group, server || unasked ? std::string() : machine_name(s->on)), {}, {}, true);
        // (The machine on the row too: the headings go as something is typed.)
        const std::string on = server || unasked || (s->on.empty() && !others) ? std::string() : "  on " + machine_name(s->on);
        for (const auto& [place, v] : s->found)
            for (const KnownMachine& x : v) row(x.name + on, x.note, {x.host, x.folder, unasked ? Row::kDistributions : Row::kGo});
        for (std::string& why : unlisted) row(std::move(why), {}, {}, true);
    }

    size_t at = items.size();
    if (!was.host.empty())
        for (size_t i = 0; i < m->rows.size(); ++i)
            if (m->rows[i] == was) at = i;
    if (at == items.size()) input_.find_state().sel = 0;
    input_.find_headings(heads);
    status_.find_set_items(items);
    if (at < items.size()) input_.find_set_rows(std::move(items), at);
    status_.find_notes(std::move(notes));

    // What is still asked; then why there is none of the kind wanted.
    const bool more = std::ranges::any_of(m->sections, [](const Machines::Section& s) { return s.waiting > 0; });
    std::string none = m->found(m->first) ? std::string() : m->none.empty() ? machines_none(m->first, m->answers()) : m->none;
    if (!none.empty() && !m->waiting(m->first)) status_.find_ask_footer(none, true);
    else status_.find_ask_footer(more ? "Looking for more machines\xE2\x80\xA6" : "");
}

void RemoteFeature::machines_chosen(const std::shared_ptr<Machines>& m, int i) {
    for (std::stop_source& s : m->looks) s.request_stop();
    if (machines_ == m) machines_.reset();
    if (i < 0 || static_cast<size_t>(i) >= m->rows.size()) return;
    const Machines::Row r = m->rows[static_cast<size_t>(i)];
    if (r.host.empty()) return;
    if (r.does == Machines::Row::kAddress) return input_.find_box_typed(FindBox::kFindFolder, r.host);
    if (r.does == Machines::Row::kDistributions) return machines_list(MachineGroup::kWsl, r.host);
    if (r.folder.empty()) return machine_go(r.host);
    session_.open_project(remote_path(r.host, r.folder));
}

void RemoteFeature::machine_go(const std::string& host) { input_.find_box_typed(FindBox::kFindFolder, remote_prefix(host) + "/~/"); }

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
    const std::string home = home_dir();
    const std::string h = !home.empty() ? home : "/tmp";
    const std::string dest = fs_kind(h + "/Downloads") == 2 ? h + "/Downloads" : h;
    status_.ask("Download " + name_of(from) + " into", dest, [this, from](const std::string& typed) {
        if (typed.empty()) return;
        std::string to = typed;
        to = from_tilde(to);
        while (to.size() > 1 && to.ends_with('/')) to.pop_back();
        carry_into(from, to);
    });
}

}  // namespace blit
