#include "machines.hpp"

#include <glob.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <utility>

#include "common.hpp"
#include "containers.hpp"
#include "fsio.hpp"
#include "jobnodes.hpp"
#include "localenvs.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "treehost.hpp"
#include "utf8.hpp"
#include "windowshost.hpp"

namespace blit {

namespace {

// (What of a note is there, one after another.)
std::string noted(std::initializer_list<std::string_view> parts) {
    std::string s;
    for (const std::string_view p : parts)
        if (!p.empty()) s += (s.empty() ? "" : ", ") + std::string(p);
    return s;
}

std::string first_line(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    s = s.substr(0, s.find('\n'));
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}

u32 cells(std::string_view s) {
    u32 w = 0;
    Joiner j;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        w += j.width(d.cp);
        i += d.len;
    }
    return w;
}

std::string padded(std::string s, u32 to) {
    if (const u32 w = cells(s); w < to) s.append(to - w, ' ');
    return s;
}

// What a list is read with: the folder in front there, and where a name's
// host is ("docker:dev", and "@box" after it on another machine).
struct Asked {
    const HopKind& kind;
    const std::string& on;
    const std::string& there;
    int code;
    std::string_view out, err;
    std::string host(std::string_view name) const { return std::string(kind.scheme) + ":" + std::string(name) + (on.empty() ? "" : "@" + on); }
};

void read_containers(const Asked& a, MachinesFound* f) {
    const std::string_view engine = std::string_view(a.kind.what).substr(0, std::string_view(a.kind.what).find(' '));  // ("Docker": short, as an image's name is long)
    for (const ContainerRow& r : containers_read(a.out, a.kind.scheme == "podman"))
        if (r.state == "running" && !r.name.empty()) f->machines.push_back({a.host(r.name), {}, r.name, noted({engine, r.image, r.status})});
}

// kubectl's columns: a namespace, a pod, its node and its containers.
void read_pods(const Asked& a, MachinesFound* f) {
    for (std::string_view rest = a.out; !rest.empty();) {
        const size_t nl = rest.find('\n');
        std::string_view line = rest.substr(0, nl);
        rest.remove_prefix(nl == std::string_view::npos ? rest.size() : nl + 1);
        std::vector<std::string_view> w;
        while (true) {
            while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.remove_prefix(1);
            if (line.empty()) break;
            const size_t end = std::min(line.find_first_of(" \t\r"), line.size());
            w.push_back(line.substr(0, end));
            line.remove_prefix(end);
        }
        if (w.size() < 4) continue;
        const std::string in(w[3]);
        const bool several = in.contains(',');
        f->machines.push_back({a.host(std::string(w[0]) + "+" + std::string(w[1])), {}, std::string(w[0]) + "/" + std::string(w[1]),
                               noted({a.kind.what, w[2] == "<none>" ? std::string_view() : w[2], several ? std::string_view(in) : std::string_view()})});
    }
}

void read_jobs(const Asked& a, MachinesFound* f) {
    const JobNodes jobs = job_nodes_read(a.kind.scheme, a.code, a.out, a.err);
    f->why = jobs.why;
    u32 ids = 0, names = 0;  // (each a column)
    for (const JobNode& j : jobs.nodes) ids = std::max(ids, cells(j.id)), names = std::max(names, cells(j.name));
    for (const JobNode& j : jobs.nodes)
        f->machines.push_back({a.host(j.at.substr(j.at.find("://") + 3)), a.there, padded(j.id, ids) + "  " + padded(j.name, names) + "  " + j.node, noted({a.kind.what, j.note})});
}

// Distrobox's, Lima's, OrbStack's and Nix's. (One that is stopped, where
// being let in does not start it, is the containers tab's to start.)
void read_envs(const Asked& a, MachinesFound* f) {
    const LocalEnvKind* kind = local_env_kind(a.kind.scheme);
    if (!kind) return;
    LocalEnvs e = local_envs_read(*kind, a.code, a.out, a.err);
    f->missing = e.missing, f->why = e.why;
    for (const ContainerRow& r : e.rows)
        if (r.state.empty() || r.state == "running" || kind->enters_stopped)
            f->machines.push_back({a.host(r.id), a.kind.same_home ? a.there : std::string(), r.name, noted({a.kind.what, r.image, r.status})});
}

void read_wsl(const Asked& a, MachinesFound* f) {
    // (The folder in front, but not a home or a drive whole: the distribution's own home is the row above it.)
    const std::string mounted = std::ranges::count(a.there, '/') > 2 && a.there != "/~" ? wsl_mounted(a.there) : std::string();
    const std::vector<WslDistro> all = wsl_list_parse(a.out);
    for (const WslDistro& d : all) {
        f->machines.push_back({a.host(d.name), {}, d.name, noted({a.kind.what, d.state, "WSL " + std::to_string(d.version), d.usual ? "the default" : ""})});
        if (!mounted.empty()) f->machines.push_back({a.host(d.name), mounted, d.name + "  " + mounted, noted({a.kind.what, "the folder in front"})});
    }
    // (wsl.exe fails where there is none, in the system's language.)
    if (all.empty() && a.code != 0) f->missing = a.err.contains("cannot find") || a.err.contains("not found");
}

// How each kind's list is read. (tests/machines_test.cpp: every kind has one.)
struct Reader {
    std::string_view scheme;
    void (*read)(const Asked&, MachinesFound*);
};
constexpr Reader kReaders[] = {
    {"docker", read_containers}, {"podman", read_containers}, {"k8s", read_pods},     {"slurm", read_jobs}, {"condor", read_jobs},
    {"distrobox", read_envs},    {"lima", read_envs},         {"orbstack", read_envs}, {"nix", read_envs},   {"wsl", read_wsl},
};

// A group's words: its heading, and what is said when it has none.
struct GroupWords {
    const char* heading;
    const char* of;       // "The ... on box could not be listed"
    const char* none;     // "None ... on box", whole but for the machine
    const char* missing;  // "... is not on box"
    const char* hint;     // (after the machine)
};
const GroupWords& words_of(MachineGroup g) {
    static constexpr GroupWords kWords[] = {
        {"Servers", "servers", "No server is known", "ssh is not", ""},
        {"Containers", "containers", "No container is running", "Neither Docker nor Podman is installed", ""},
        {"Kubernetes pods", "Kubernetes pods", "No pod is running that kubectl can see", "kubectl is not installed", ""},
        {"Jobs' nodes", "jobs", "No job of yours is running", "", ""},
        {"Linux environments", "Linux environments", "No Linux environment is", "No tool for Linux environments is installed", ""},
        {"WSL distributions", "WSL distributions", "No WSL distribution is installed", "WSL is not installed", " (wsl --install, in a terminal there)"},
    };
    return kWords[static_cast<size_t>(g)];
}

// "box", "box and lab", "a, b and c", each once.
std::string listed(const std::vector<std::string>& names) {
    std::vector<std::string> each;
    for (const std::string& n : names)
        if (std::ranges::find(each, n) == each.end()) each.push_back(n);
    std::string s;
    for (size_t i = 0; i < each.size(); ++i) s += (i == 0 ? "" : i + 1 == each.size() ? " and " : ", ") + each[i];
    return s;
}

void ssh_hosts_in(const std::string& file, int depth, std::vector<std::string>& out) {
    std::string text;
    if (!fs_read(file, &text)) return;
    std::string_view all = text;
    const auto word = [](std::string_view& line) {
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '=')) line.remove_prefix(1);
        size_t k = 0;
        if (!line.empty() && line.front() == '"') {
            k = line.find('"', 1);
            const std::string_view w = line.substr(1, k == std::string_view::npos ? std::string_view::npos : k - 1);
            line.remove_prefix(k == std::string_view::npos ? line.size() : k + 1);
            return w;
        }
        while (k < line.size() && line[k] != ' ' && line[k] != '\t' && line[k] != '\r' && line[k] != '=') ++k;
        const std::string_view w = line.substr(0, k);
        line.remove_prefix(k);
        return w;
    };
    while (!all.empty()) {
        const size_t nl = all.find('\n');
        std::string_view line = all.substr(0, nl);
        all = nl == std::string_view::npos ? std::string_view{} : all.substr(nl + 1);
        const std::string key = str_lower(word(line));
        if (key == "include") {
            if (depth >= 16) continue;
            for (std::string_view pat = word(line); !pat.empty(); pat = word(line)) {
                std::string full(pat);
                if (full.starts_with("~/")) full = home_dir() + full.substr(1);
                else if (full[0] != '/') full = home_dir() + "/.ssh/" + full;
                glob_t g{};
                if (::glob(full.c_str(), 0, nullptr, &g) == 0)
                    for (size_t i = 0; i < g.gl_pathc; ++i) ssh_hosts_in(g.gl_pathv[i], depth + 1, out);
                globfree(&g);
            }
            continue;
        }
        if (key != "host") continue;
        for (std::string_view name = word(line); !name.empty(); name = word(line))
            if (name.find_first_of("*?!") == std::string_view::npos && std::ranges::find(out, name) == out.end()) out.emplace_back(name);
    }
}

}  // namespace

MachinesFound machines_read(const HopKind& kind, const std::string& on, const std::string& there, int code, std::string_view out, std::string_view err) {
    MachinesFound f;
    if (out.starts_with(kHopNone)) return f.missing = true, f;
    const auto* r = std::ranges::find(kReaders, kind.scheme, &Reader::scheme);
    if (r == std::end(kReaders)) return f.why = "blit cannot read their list", f;
    r->read({kind, on, there, code, out, err}, &f);
    if (code == 0 || f.missing || !f.why.empty() || !f.machines.empty() || kind.windows) return f;
    std::string_view said = err.empty() ? out : err;
    if (kind.scheme == "k8s") {
        // (Where kubectl looks with no cluster set up: it came with Docker Desktop, say, and is not used.)
        if (said.find("localhost:8080") != std::string_view::npos) return f.missing = true, f;
        // (Its log's lines come first, its own words last.)
        while (!said.empty() && std::isspace(static_cast<unsigned char>(said.back()))) said.remove_suffix(1);
        said.remove_prefix(said.rfind('\n') + 1);
    }
    f.why = first_line(said);
    if (f.why.empty()) f.why = "it ended with " + std::to_string(code);
    return f;
}

std::vector<KnownMachine> server_machines(const std::vector<std::string>& recent, const std::vector<std::string>& named) {
    std::vector<std::string> hosts, rest;
    std::vector<std::pair<std::string, std::string>> folders;  // (host, path there), the latest first
    for (const std::string& r : recent) {
        std::string host, there;
        if (!split_remote(r, &host, &there) || tree_address(r) || hop_host(host)) continue;
        if (std::ranges::find(hosts, host) == hosts.end()) hosts.push_back(host);
        folders.emplace_back(std::move(host), std::move(there));
    }
    for (const std::string& n : named)
        if (!hop_host(n) && std::ranges::find(hosts, n) == hosts.end() && std::ranges::find(rest, n) == rest.end()) rest.push_back(n);
    std::ranges::sort(rest, [](const std::string& a, const std::string& b) {
        const std::string x = str_lower(a), y = str_lower(b);
        return x != y ? x < y : a < b;
    });
    std::vector<KnownMachine> out;
    for (const std::string& h : hosts) {
        out.push_back({h, {}, h, "ssh"});
        int n = 0;
        for (const auto& [host, there] : folders)
            if (host == h && there != "/" && n++ < 3) out.push_back({h, there, h + there, "ssh, a folder opened lately"});
    }
    for (const std::string& h : rest) out.push_back({h, {}, h, "ssh"});
    return out;
}

// (Match names no machine: it is ssh's to apply. Files included are followed as deep as ssh allows, 16.)
std::vector<std::string> ssh_hosts() {
    std::vector<std::string> out;
    ssh_hosts_in(home_dir() + "/.ssh/config", 0, out);
    return out;
}

std::string machine_address(std::string_view typed) {
    const std::string t(str_trim(typed, " \t"));
    if (t.empty() || t.front() == '-' || t.front() == '/' || t.find_first_of(" \t") != std::string::npos) return {};
    const std::string whole = t.contains("://") ? t : "ssh://" + t;
    std::string host, there;
    if (!whole.starts_with("ssh://") && !hop_scheme(whole)) return {};
    if (!split_remote(whole, &host, &there) || host.empty()) return {};
    return there == "/" && !whole.ends_with("/") ? remote_prefix(host) + "/~/" : whole;
}

std::string machine_heading(MachineGroup group, const std::string& on) { return words_of(group).heading + (on.empty() ? std::string() : " on " + on); }

std::string machines_none(MachineGroup group, const std::vector<MachinesAsked>& asked) {
    const GroupWords& w = words_of(group);
    std::vector<std::string> empty, lacking;
    std::string why;
    for (const MachinesAsked& a : asked) {
        if (!a.kind || a.kind->group != group) continue;
        if (a.count) return {};
        if (!a.why.empty() && why.empty()) why = std::string("The ") + w.of + " on " + a.on + " could not be listed: " + a.why;
        (a.missing ? lacking : empty).push_back(a.on);
    }
    if (!why.empty()) return why;
    if (!empty.empty()) return std::string(w.none) + " on " + listed(empty) + (group == MachineGroup::kWsl ? " (wsl --install -d Ubuntu, in a terminal there)" : "");
    if (lacking.empty()) return {};
    if (group == MachineGroup::kJobs) return "No batch system (" + job_systems() + ") is on " + listed(lacking);
    return std::string(w.missing) + " on " + listed(lacking) + w.hint;
}

std::string machines_unlisted(const MachinesAsked& asked) {
    if (!asked.kind || asked.why.empty()) return {};
    return std::string(asked.kind->lister ? asked.kind->lister : asked.kind->program) + " could not list them: " + asked.why;
}

}  // namespace blit
