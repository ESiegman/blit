#pragma once
// Known-vulnerable packages: a lockfile's (or requirements file's)
// packages checked against the vulnerability databases, by osv-scanner
// (OSV's, any ecosystem it reads: requirements.txt, poetry.lock, uv.lock,
// package-lock.json, Cargo.lock, go.sum, conanfile, vcpkg's...) or by
// pip-audit (PyPI's, Python's). Their JSON read into one shape: each
// package's advisories, the versions that fix them, and the line of the
// file that names it, for the Problems tab.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

struct VulnHit {
    std::string source;     // the file that names the package (as the tool gave it)
    std::string name, version, ecosystem;
    std::string id;                    // the advisory (GHSA-..., PYSEC-..., RUSTSEC-...)
    std::vector<std::string> aliases;  // its other names (CVE-...)
    std::string summary;               // a line of it
    std::vector<std::string> fixed;    // the versions that fix it ("" none known)
    std::string severity;              // osv-scanner's group's max severity (a CVSS score), else the advisory's own word ("high"), else ""
};
// A severity as a CVSS score (a word's: the least it stands for), 0 where
// there is none; and whether it is high or critical (7 and up), which makes
// it an error in Problems.
double vuln_score(const VulnHit& h);
bool vuln_high(const VulnHit& h);
// An advisory as its row in Problems says it: the package, the advisory (and
// its CVE), its severity, a line of it, what fixes it.
std::string vuln_message(const VulnHit& h);
// An advisory the project accepts (accepted.hpp), as the page has it.
struct VulnAccepted {
    VulnHit hit;
    std::string reason, until;
};
// osv-scanner's JSON (`osv-scanner scan source --format json`): each
// group of advisories that are one (its ids) one hit, under the first id.
std::vector<VulnHit> vuln_osv(std::string_view json);
// pip-audit's JSON (`pip-audit -f json`: {"dependencies": [...]}, or the
// bare list older ones print), for SOURCE (the file it was given).
std::vector<VulnHit> vuln_pip_audit(std::string_view json, const std::string& source);
// The packages pip-audit looked at, each name as it gives it (osv-scanner
// names only those with an advisory).
std::vector<std::string> vuln_pip_packages(std::string_view json);
// Which line (from 1) of a lockfile or requirements file names each package
// (its name as PyPI compares them: case and -_. alike), 0 if none: the file
// read once, however many advisories are of it. Of several copies of one (npm
// installs some inside others), the one of the version asked for, else the
// first installed; a line that only asks for it comes after those.
class VulnLines {
public:
    VulnLines() = default;
    explicit VulnLines(std::string_view text);
    u32 line(std::string_view name, std::string_view version = {}) const;

private:
    struct Entry {
        u32 line = 0;
        std::string version;     // "" where the file names none
        bool installed = false;  // (an entry of its own, not one package's need of another)
    };
    std::unordered_map<std::string, std::vector<Entry>> named_;
};
// A page: the packages and their advisories, the highest severity first,
// what fixes each, and how to read one (osv.dev's page for it); the accepted
// ones apart, after them.
std::string vuln_markdown(const std::vector<VulnHit>& hits, const std::string& tool, const std::vector<std::string>& sources, const std::vector<VulnAccepted>& accepted = {});

}  // namespace blit
