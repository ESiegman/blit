// "Check the packages for known vulnerabilities" (vulnscan.hpp): osv-scanner
// over the project (every lockfile it reads), else pip-audit over its
// requirements files (else its pyproject.toml); what they found on a page,
// and each advisory a Problems row at the line of the file that names its
// package, an error where it is high or critical. Both ask the databases over
// the network. One the project accepts, with a reason and until a day
// (accepted.hpp), is not in Problems, and apart on the page.
#include <algorithm>
#include <map>
#include <set>

#include <unistd.h>

#include "appaccepted.hpp"
#include "appvulns.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "vulnscan.hpp"

namespace blit {

void VulnsFeature::scan() {
    std::string root = workspace_.git_root();
    if (root.empty() && workspace_.open_folder()) root = *workspace_.open_folder();
    if (root.empty() || is_remote(root)) return status_.notify("Checking the packages: a project folder on this machine", 1);
    python_.python_exe_when(root, [this, root](const std::string& python) { scan(root, python); });
}

void VulnsFeature::scan(const std::string& root, const std::string& python) {
    const std::string dir = cache_dir() + "/vulns";
    std::string why;
    (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
    for (const std::string& f : files_under(dir, {".json", ".list", ".err"}, 0, 1000)) ::unlink((f.starts_with("/") ? f : dir + "/" + f).c_str());
    const std::string d = sh_word(dir);
    // (pip-audit: the one beside the project's Python, where Install puts it, else the PATH's.)
    const std::string beside = python.empty() ? std::string() : sh_word(parent_of(python) + "/pip-audit");
    const std::string pa = "\"$A\" -f json --progress-spinner off";
    // (pip-audit: a pinned file checked as it is, --no-deps --disable-pip;
    // one it cannot take so, resolved in a virtual environment of its own.)
    const std::string cmd =
        "A=pip-audit; " + (beside.empty() ? std::string() : "[ -x " + beside + " ] && A=" + beside + "; ") +
        "if command -v osv-scanner >/dev/null 2>&1; then echo osv-scanner; "
        "osv-scanner scan source -r --format json . > " + d + "/osv.json 2> " + d + "/osv.err || [ -s " + d + "/osv.json ] || osv-scanner --format json -r . > " + d + "/osv.json 2>> " + d + "/osv.err; "
        "elif command -v \"$A\" >/dev/null 2>&1; then echo pip-audit; i=0; "
        "for f in requirements*.txt requirements/*.txt; do [ -f \"$f\" ] || continue; i=$((i+1)); echo \"$f\" >> " + d + "/pip.list; "
        + pa + " --no-deps --disable-pip -r \"$f\" > " + d + "/pip-$i.json 2>> " + d + "/pip.err || [ -s " + d + "/pip-$i.json ] || " + pa + " -r \"$f\" > " + d + "/pip-$i.json 2>> " + d + "/pip.err; done; "
        "if [ $i = 0 ] && [ -f pyproject.toml ]; then echo pyproject.toml >> " + d + "/pip.list; " + pa + " . > " + d + "/pip-1.json 2>> " + d + "/pip.err; fi; "
        "else echo none; fi";
    status_.notify("Checking the packages for known vulnerabilities\xE2\x80\xA6");
    tasks_.host_run({}, {"sh", "-c", cmd}, root, [this, root, dir, python](int, const std::string& out, const std::string&) {
        status_.unnotify("Checking the packages for known vulnerabilities\xE2\x80\xA6");
        std::string tool = out.substr(0, out.find('\n'));
        if (tool == "none" || tool.empty()) {
            // (Offered: pip-audit for a Python project, which it is enough for.)
            const bool py = fs_kind(root + "/pyproject.toml") == 1 || fs_kind(root + "/requirements.txt") == 1 || fs_kind(root + "/requirements") == 2;
            missing_note(py ? python_need("pip-audit", python) : "osv-scanner", "");
            return status_.notify((py ? "Neither osv-scanner nor pip-audit is installed on " : "Neither pip-audit nor osv-scanner is installed on ") + machine_name(""), 1);
        }
        std::vector<VulnHit> hits;
        std::vector<std::string> sources, packages;
        std::string text, err;
        if (tool == "osv-scanner") {
            fs_read(dir + "/osv.json", &text, 64u << 20);
            fs_read(dir + "/osv.err", &err, 1u << 20);
            json::Doc probe;
            if (text.empty() || !probe.parse(text)) {
                // (128: no lockfile it reads; else it could not ask, or failed.)
                const bool none = err.find("No package sources found") != std::string::npos || err.find("no package sources") != std::string::npos;
                std::string last = err;
                while (!last.empty() && last.back() == '\n') last.pop_back();
                last = last.substr(last.rfind('\n') == std::string::npos ? 0 : last.rfind('\n') + 1);
                return status_.notify(none ? std::string("osv-scanner found no lockfile it reads in the project") : "osv-scanner failed" + (last.empty() ? std::string() : ": " + last), 1);
            }
            hits = vuln_osv(text);
            for (const json::Value r : probe.root()["results"]) {
                std::string s(r["source"]["path"].str());
                if (s.starts_with(root + "/")) s = s.substr(root.size() + 1);
                if (std::ranges::find(sources, s) == sources.end()) sources.push_back(s);
            }
        } else {
            std::string list;
            fs_read(dir + "/pip.list", &list, 1u << 20);
            size_t i = 0;
            for (size_t at = 0; at < list.size();) {
                size_t nl = list.find('\n', at);
                if (nl == std::string::npos) nl = list.size();
                const std::string src = list.substr(at, nl - at);
                at = nl + 1;
                ++i;
                text.clear();
                if (!fs_read(dir + "/pip-" + std::to_string(i) + ".json", &text, 64u << 20) || text.empty()) continue;
                sources.push_back(src);
                for (VulnHit& h : vuln_pip_audit(text, src)) hits.push_back(std::move(h));
                for (std::string& name : vuln_pip_packages(text)) packages.push_back(std::move(name));
            }
            if (list.empty()) return status_.notify("pip-audit: no requirements file or pyproject.toml in the project", 1);
            if (sources.empty()) {
                fs_read(dir + "/pip.err", &err, 1u << 20);
                while (!err.empty() && err.back() == '\n') err.pop_back();
                return status_.notify("pip-audit failed" + (err.empty() ? std::string() : ": " + err.substr(err.rfind('\n') == std::string::npos ? 0 : err.rfind('\n') + 1)), 1);
            }
        }
        // Each advisory at the line of the file that names its package.
        found_.clear();
        std::map<std::string, VulnLines> read;  // (by the file's path: each read once)
        for (VulnHit& h : hits) {
            BuildProblem b;
            b.path = h.source.starts_with("/") ? h.source : root + "/" + h.source;
            const auto [lines, fresh] = read.try_emplace(b.path);
            if (std::string file; fresh && fs_read(b.path, &file, 16u << 20)) lines->second = VulnLines(file);
            b.line = std::max(lines->second.line(h.name, h.version), 1u);
            b.severity = vuln_high(h) ? 1 : 2;
            b.message = vuln_message(h);
            b.code = h.id;
            found_.push_back({std::move(h), std::move(b)});
        }
        root_ = root, tool_ = tool, sources_ = std::move(sources), looked_ = std::move(packages);
        tell();
        accepted_tell(panels_);
        panels_.open_page(kPage, page());
        std::set<std::string> of;
        size_t left = 0;
        const AcceptedStore accepted = accepted_load(root_);
        for (const Found& f : found_)
            if (!accepted.find(finding(f.hit))) ++left, of.insert(f.hit.name + " " + f.hit.version);
        const std::string besides = left == found_.size() ? "" : "; " + std::to_string(found_.size() - left) + " accepted";
        status_.notify((left == 0 ? "No known vulnerability in the packages (" + tool + ")"
                                  : std::to_string(left) + (left == 1 ? " advisory" : " advisories") + " in " + std::to_string(of.size()) + (of.size() == 1 ? " package" : " packages") + " (" + tool + "): see Problems") + besides,
                       left == 0 ? 0 : 1);
    });
}

// An advisory as an entry is held against it: by any of its names.
AcceptedFinding VulnsFeature::finding(const VulnHit& h) { return {Accepted::kAdvisory, h.id, h.name, {}, 0, h.aliases}; }

void VulnsFeature::tell() {
    const AcceptedStore accepted = accepted_load(root_);
    std::vector<BuildProblem> problems;
    for (const Found& f : found_)
        if (!accepted.find(finding(f.hit))) problems.push_back(f.problem);
    panels_.problems(&problems_, "Vulnerable packages", std::move(problems));
    AcceptedLook look;
    look.root = root_;
    look.use = [this](const Accepted& a) -> AcceptedUse {
        if (a.kind != Accepted::kAdvisory) return {};
        const i64 n = std::ranges::count_if(found_, [&](const Found& f) { return accepted_matches(a, finding(f.hit)); });
        // (pip-audit knows of Python's packages alone: nothing is said of one it did not look at.)
        const auto same = [&](const std::string& name) { return accepted_matches(a, {Accepted::kAdvisory, a.what, name, {}, 0}); };
        if (!n && tool_ != "osv-scanner" && std::ranges::none_of(looked_, same)) return {};
        return {n, n ? "" : tool_ + " finds no " + a.what + " in " + a.where + " now"};
    };
    look.again = [this] { tell(); };
    accepted_looks().put("Packages", std::move(look));
}

std::string VulnsFeature::page() const {
    const AcceptedStore accepted = accepted_load(root_);
    std::vector<VulnHit> hits;
    std::vector<VulnAccepted> apart;
    for (const Found& f : found_) {
        if (const Accepted* a = accepted.find(finding(f.hit))) apart.push_back({f.hit, a->reason, a->until});
        else hits.push_back(f.hit);
    }
    return vuln_markdown(hits, tool_, sources_, apart);
}

const VulnsFeature::Found* VulnsFeature::found(const BuildProblem& p) const {
    for (const Found& f : found_)
        if (p.code == f.problem.code && p.line == f.problem.line && p.path == f.problem.path && p.message == f.problem.message) return &f;
    return nullptr;
}

bool VulnsFeature::has(const BuildProblem& p) const { return found(p) != nullptr; }

void VulnsFeature::accept(const BuildProblem& p, std::function<void()> then) {
    const Found* f = found(p);
    if (!f) return;
    Accepted a;
    a.kind = Accepted::kAdvisory, a.what = f->hit.id, a.where = f->hit.name;
    accepted_ask(status_, "Why is " + a.what + " in " + a.where + " accepted?", [this, a, root = root_, then = std::move(then)](const std::string& reason, const std::string& until) mutable {
        a.reason = reason;
        accepted_ask_until(status_, until, [this, a, root, then](const std::string& day) mutable {
            a.until = day;
            const u64 now = static_cast<u64>(std::ranges::count_if(found_, [&](const Found& x) { return accepted_matches(a, finding(x.hit)); }));
            accepted_keep(status_, root, a, now, [this, a, then](const std::string& file) {
                tell();
                accepted_tell(panels_);
                then();
                status_.notify("Accepted until " + a.until + ": " + a.what + " in " + a.where + " (" + file + ")");
            });
        });
    });
}

}  // namespace blit
