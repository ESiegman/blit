#include "localenvs.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>
#include <utility>

#include "hops.hpp"
#include "json.hpp"

namespace blit {

namespace {

using Words = LocalEnvKind::Words;

std::string trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}

void each_line(std::string_view out, const std::function<void(std::string_view)>& each) {
    while (!out.empty()) {
        const size_t nl = out.find('\n');
        std::string_view l = out.substr(0, nl);
        out.remove_prefix(nl == std::string_view::npos ? out.size() : nl + 1);
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (!l.empty()) each(l);
    }
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// `distrobox list`: ID | NAME | STATUS | IMAGE, a line each (it has no JSON).
std::vector<ContainerRow> distrobox_read(std::string_view out) {
    std::vector<ContainerRow> rows;
    each_line(out, [&](std::string_view l) {
        std::vector<std::string> cells;
        for (;;) {
            const size_t bar = l.find('|');
            cells.push_back(trimmed(l.substr(0, bar)));
            if (bar == std::string_view::npos) break;
            l.remove_prefix(bar + 1);
        }
        // (Its header; and what it makes of an image whose labels hold a line's end.)
        const bool id = !cells[0].empty() && std::ranges::all_of(cells[0], [](unsigned char c) { return std::isxdigit(c) != 0; });
        if (cells.size() < 4 || !id || cells[1].empty()) return;
        ContainerRow r;
        r.id = r.name = cells[1], r.status = cells[2], r.image = cells[3];
        r.state = r.status.starts_with("Up") || r.status.starts_with("running") ? "running" : "exited";
        rows.push_back(std::move(r));
    });
    return rows;
}

// `limactl list --json`: an object a line.
std::vector<ContainerRow> lima_read(std::string_view out) {
    std::vector<ContainerRow> rows;
    each_line(out, [&](std::string_view l) {
        json::Doc j;
        if (!j.parse(std::string(l)) || j.root()["name"].str().empty()) return;
        const json::Value v = j.root();
        ContainerRow r;
        r.id = r.name = std::string(v["name"].str());
        r.status = std::string(v["status"].str()), r.state = lower(r.status);
        r.image = std::string(v["vmType"].str());
        if (const std::string_view arch = v["arch"].str(); !arch.empty()) r.image += (r.image.empty() ? "" : " ") + std::string(arch);
        if (v["cpus"].number() > 0) r.size = std::to_string(static_cast<int>(v["cpus"].number())) + " CPUs";
        if (const double bytes = v["memory"].number(); bytes > 0) {
            char gib[32];
            std::snprintf(gib, sizeof gib, "%.3g GiB", bytes / (1024.0 * 1024 * 1024));
            r.size += (r.size.empty() ? "" : ", ") + std::string(gib);
        }
        rows.push_back(std::move(r));
    });
    return rows;
}

// `orbctl list --format json`: one array. (Its own machine, the one its
// containers run in, is not one to work in.)
std::vector<ContainerRow> orbstack_read(std::string_view out) {
    std::vector<ContainerRow> rows;
    json::Doc j;
    if (!j.parse(std::string(out))) return rows;
    for (const json::Value v : j.root()) {
        if (v["name"].str().empty() || v["builtin"].boolean()) continue;
        ContainerRow r;
        r.id = r.name = std::string(v["name"].str());
        r.status = std::string(v["state"].str()), r.state = lower(r.status);
        const json::Value image = v["image"];
        for (const char* key : {"distro", "version", "arch"})
            if (const std::string_view s = image[key].str(); !s.empty()) r.image += (r.image.empty() ? "" : " ") + std::string(s);
        rows.push_back(std::move(r));
    }
    return rows;
}

// What kNixList prints: the file found ("flake /p", "file /p/shell.nix"),
// then for a flake its shells ("shells [...]"), or why they are not known.
std::vector<ContainerRow> nix_read(std::string_view out) {
    std::vector<ContainerRow> rows;
    std::string flake, why;
    std::vector<std::string> shells;
    auto row = [&](const std::string& at, const char* from) {
        ContainerRow r;
        r.id = hop_name(at);
        r.name = hop_label("nix:" + r.id).substr(4);
        r.image = from;
        r.files = at.substr(0, at.rfind('#'));
        return r;
    };
    each_line(out, [&](std::string_view l) {
        if (l.starts_with("flake ")) flake = std::string(l.substr(6));
        else if (l.starts_with("file ")) rows.push_back(row(std::string(l.substr(5)), l.ends_with("/shell.nix") ? "shell.nix" : "default.nix"));
        else if (l.starts_with("why ")) why = trimmed(l.substr(4));
        else if (l.starts_with("shells ")) {
            json::Doc j;
            if (j.parse(std::string(l.substr(7))))
                for (const json::Value v : j.root())
                    if (v.is_string()) shells.emplace_back(v.str());
        }
    });
    if (flake.empty()) return rows;
    // (`nix develop` with no name: the shell called default, else the
    // package a flake with no shells builds.)
    std::vector<ContainerRow> all;
    all.push_back(row(flake, "flake.nix"));
    if (!why.empty()) all.back().status = why;
    for (const std::string& s : shells)
        if (s != "default") all.push_back(row(flake + "#" + s, "flake.nix"));
    all.insert(all.end(), std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
    return all;
}

// The folder's flake.nix, and its shell.nix (or default.nix), or the nearest
// folder's above it that has one; and the shells the flake has for this
// system (nothing built, nothing written).
constexpr const char* kNixList =
    "d=$1; [ -n \"$d\" ] || exit 0; "
    "while :; do found=; [ -f \"$d/flake.nix\" ] && found=1; for f in shell.nix default.nix; do [ -f \"$d/$f\" ] && { found=1; echo \"file $d/$f\"; break; }; done; "
    "[ -n \"$found\" ] && break; case \"$d\" in /|.|\"\") exit 0;; esac; d=$(dirname \"$d\"); done; "
    "[ -f \"$d/flake.nix\" ] || exit 0; echo \"flake $d\"; "
    "e=$(mktemp) || exit 0; "
    "if s=$(\"$p\" eval --extra-experimental-features 'nix-command flakes' --no-write-lock-file --impure --json \"$d#devShells\" "
    "--apply 's: builtins.attrNames (s.${builtins.currentSystem} or {})' 2>\"$e\"); then echo \"shells $s\"; "
    "else w=$(grep 'error:' \"$e\" | tail -n 1); case \"$w\" in *'does not provide attribute'*) ;; *) echo \"why $w\";; esac; fi; rm -f \"$e\"";

constexpr LocalEnvKind kKinds[] = {
    {.scheme = "distrobox",
     .title = "Distrobox",
     .tool = "Distrobox",
     .list = "exec \"$p\" list --no-color",
     .read = distrobox_read,
     .enters_stopped = true,
     .shell = [](const std::string& n) { return Words{"enter", "--name", n}; },
     .start = [](const std::string& n) { return Words{"enter", "--no-tty", "--name", n, "--", "true"}; },
     .stop = [](const std::string& n) { return Words{"stop", "--yes", n}; },
     .remove = [](const std::string& n) { return Words{"rm", "--yes", "--force", n}; }},
    {.scheme = "lima",
     .title = "Lima virtual machines",
     .tool = "Lima",
     .list = "exec \"$p\" list --json",
     .read = lima_read,
     .shell = [](const std::string& n) { return Words{"shell", n}; },
     .start = [](const std::string& n) { return Words{"start", "--tty=false", n}; },
     .stop = [](const std::string& n) { return Words{"stop", n}; },
     .remove = [](const std::string& n) { return Words{"delete", "--force", n}; },
     .inspect = [](const std::string& n) { return Words{"list", "--json", n}; }},
    {.scheme = "orbstack",
     .title = "OrbStack machines",
     .tool = "OrbStack",
     .list = "exec \"$p\" list --format json",
     .read = orbstack_read,
     .shell = [](const std::string& n) { return Words{"run", "-m", n}; },
     .start = [](const std::string& n) { return Words{"start", n}; },
     .stop = [](const std::string& n) { return Words{"stop", n}; },
     .remove = [](const std::string& n) { return Words{"delete", "--force", n}; },
     .inspect = [](const std::string& n) { return Words{"info", n, "--format", "json"}; }},
    {.scheme = "nix",
     .title = "Nix shells of the folder",
     .tool = "Nix",
     .list = kNixList,
     .read = nix_read,
     .enters_stopped = true,
     .shell = [](const std::string& n) {
         const std::string at = hop_name_path(n);
         Words w = {"develop", "--extra-experimental-features", "nix-command flakes"};
         if (at.ends_with(".nix")) w.push_back("--file");
         w.push_back(at);
         return w;
     }},
};

}  // namespace

std::span<const LocalEnvKind> local_env_kinds() { return kKinds; }

const LocalEnvKind* local_env_kind(std::string_view scheme) {
    const auto* k = std::ranges::find(kKinds, scheme, &LocalEnvKind::scheme);
    return k == std::end(kKinds) ? nullptr : k;
}

std::vector<std::string> local_env_list(const LocalEnvKind& kind, const std::string& folder) {
    const HopKind* hop = hop_kind(std::string(kind.scheme) + ":x");
    const std::string p = hop ? hop_program(*hop) : std::string("\"\"");
    return {"/bin/sh", "-c", "p=" + p + "; command -v \"$p\" >/dev/null 2>&1 || { echo BLIT-MISSING; exit 0; }; " + kind.list, "sh", folder};
}

LocalEnvs local_envs_read(const LocalEnvKind& kind, int code, std::string_view out, std::string_view err) {
    LocalEnvs e;
    if (out.starts_with("BLIT-MISSING")) return e.missing = true, e;
    if (code != 0) {
        each_line(err.empty() ? out : err, [&](std::string_view l) {
            if (e.why.empty()) e.why = trimmed(l);
        });
        if (e.why.empty()) e.why = std::string(kind.tool) + " ended with " + std::to_string(code);
        return e;
    }
    e.rows = kind.read(out);
    for (ContainerRow& r : e.rows) r.kind = ContainerRow::kEnv, r.scheme = std::string(kind.scheme);
    return e;
}

std::vector<std::string> local_env_place(const std::string& folder) {
    return {"/bin/sh", "-c", "[ -n \"$1\" ] && cd \"$1\" 2>/dev/null || cd; printf 'BLIT-AT %s\\n' \"$(pwd)\"", "sh", folder};
}

std::string local_env_place_read(std::string_view out) {
    std::string at;  // (after whatever a shell's own hook prints)
    each_line(out, [&](std::string_view l) {
        if (l.starts_with("BLIT-AT /")) at = std::string(l.substr(8));
    });
    return at;
}

}  // namespace blit
