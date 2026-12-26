// "Check the packages for known vulnerabilities" (vulnscan.hpp): osv-scanner
// over the project (every lockfile it reads), else pip-audit over its
// requirements files (else its pyproject.toml); what they found on a page,
// and each advisory a Problems row at the line of the file that names its
// package. Both ask the databases over the network.
#include <algorithm>
#include <map>

#include <unistd.h>

#include "appvulns.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "vulnscan.hpp"

namespace blit {

void VulnsFeature::scan() {
    std::string root = workspace_.git_root();
    if (root.empty() && workspace_.open_folder()) root = *workspace_.open_folder();
    if (root.empty() || is_remote(root)) return status_.notify("Checking the packages: a project folder on this machine", 1);
    const std::string dir = cache_dir() + "/vulns";
    std::string why;
    (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
    for (const std::string& f : files_under(dir, {".json", ".list", ".err"}, 0, 1000)) ::unlink((f.starts_with("/") ? f : dir + "/" + f).c_str());
    const std::string d = sh_word(dir);
    const std::string pa = "pip-audit -f json --progress-spinner off";
    // (pip-audit: a pinned file checked as it is, --no-deps --disable-pip;
    // one it cannot take so, resolved in a virtual environment of its own.)
    const std::string cmd =
        "if command -v osv-scanner >/dev/null 2>&1; then echo osv-scanner; "
        "osv-scanner scan source -r --format json . > " + d + "/osv.json 2> " + d + "/osv.err || [ -s " + d + "/osv.json ] || osv-scanner --format json -r . > " + d + "/osv.json 2>> " + d + "/osv.err; "
        "elif command -v pip-audit >/dev/null 2>&1; then echo pip-audit; i=0; "
        "for f in requirements*.txt requirements/*.txt; do [ -f \"$f\" ] || continue; i=$((i+1)); echo \"$f\" >> " + d + "/pip.list; "
        + pa + " --no-deps --disable-pip -r \"$f\" > " + d + "/pip-$i.json 2>> " + d + "/pip.err || [ -s " + d + "/pip-$i.json ] || " + pa + " -r \"$f\" > " + d + "/pip-$i.json 2>> " + d + "/pip.err; done; "
        "if [ $i = 0 ] && [ -f pyproject.toml ]; then echo pyproject.toml >> " + d + "/pip.list; " + pa + " . > " + d + "/pip-1.json 2>> " + d + "/pip.err; fi; "
        "else echo none; fi";
    status_.notify("Checking the packages for known vulnerabilities\xE2\x80\xA6");
    tasks_.host_run({}, {"sh", "-c", cmd}, root, [this, root, dir](int, const std::string& out, const std::string&) {
        status_.unnotify("Checking the packages for known vulnerabilities\xE2\x80\xA6");
        std::string tool = out.substr(0, out.find('\n'));
        if (tool == "none" || tool.empty())
            return status_.notify("Neither osv-scanner nor pip-audit is installed (brew install osv-scanner, or pip install pip-audit for Python's packages)", 1);
        std::vector<VulnHit> hits;
        std::vector<std::string> sources;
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
            }
            if (list.empty()) return status_.notify("pip-audit: no requirements file or pyproject.toml in the project", 1);
            if (sources.empty()) {
                fs_read(dir + "/pip.err", &err, 1u << 20);
                while (!err.empty() && err.back() == '\n') err.pop_back();
                return status_.notify("pip-audit failed" + (err.empty() ? std::string() : ": " + err.substr(err.rfind('\n') == std::string::npos ? 0 : err.rfind('\n') + 1)), 1);
            }
        }
        // Each advisory at the line of the file that names its package.
        std::vector<BuildProblem> problems;
        std::map<std::string, VulnLines> read;  // (by the file's path: each read once)
        for (const VulnHit& h : hits) {
            BuildProblem b;
            b.path = h.source.starts_with("/") ? h.source : root + "/" + h.source;
            const auto [lines, fresh] = read.try_emplace(b.path);
            if (std::string file; fresh && fs_read(b.path, &file, 16u << 20)) lines->second = VulnLines(file);
            b.line = std::max(lines->second.line(h.name, h.version), 1u);
            b.severity = 2;
            std::string fix;
            for (const std::string& f : h.fixed) fix += (fix.empty() ? "" : ", ") + f;
            // (Its CVE named, where it has one: what the rest of the world calls it.)
            std::string aka = h.aliases.empty() ? std::string() : h.aliases.front();
            for (const std::string& a : h.aliases)
                if (a.starts_with("CVE-")) {
                    aka = a;
                    break;
                }
            b.message = h.name + " " + h.version + ": " + h.id + (aka.empty() ? "" : " (" + aka + ")") + (h.summary.empty() ? "" : ", " + h.summary) +
                        (fix.empty() ? std::string("; no fixed version known") : "; fixed in " + fix);
            b.code = h.id;
            problems.push_back(std::move(b));
        }
        panels_.problems(&problems_, "Vulnerable packages", std::move(problems));
        panels_.open_page("Vulnerable packages", vuln_markdown(hits, tool, sources));
        size_t packages = 0;
        for (size_t i = 0; i < hits.size(); ++i)
            if (std::none_of(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(i), [&](const VulnHit& o) { return o.name == hits[i].name && o.version == hits[i].version; })) ++packages;
        status_.notify(hits.empty() ? "No known vulnerability in the packages (" + tool + ")"
                            : std::to_string(hits.size()) + (hits.size() == 1 ? " advisory" : " advisories") + " in " + std::to_string(packages) + (packages == 1 ? " package" : " packages") + " (" + tool + "): see Problems",
               hits.empty() ? 0 : 1);
    });
}

}  // namespace blit
