// Known-vulnerable packages (vulnscan.hpp): osv-scanner's report (its
// documented JSON: a group of advisories that are one, one hit), pip-audit's
// (a real run's, cut down: it lists an advisory twice), a package's line
// in a requirements file, a package-lock.json and a TOML lock, the page.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "vulnscan.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string list(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : ",") + s;
    return out;
}

static std::string hits(const std::vector<VulnHit>& v) {
    std::string out;
    for (const VulnHit& h : v)
        out += h.name + " " + h.version + " " + h.id + " [" + list(h.aliases) + "] fix " + list(h.fixed) + (h.severity.empty() ? "" : " sev " + h.severity) + " | " + h.summary + "\n";
    return out;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/vulnscan";
    const std::vector<VulnHit> osv = vuln_osv(slurp(dir + "/osv.json"));
    check("osv-scanner's groups", hits(osv),
          "jinja2 2.10 GHSA-462w-v97r-4m45 [CVE-2019-10906,PYSEC-2019-217] fix 2.10.1 sev 8.6 | Jinja2 sandbox escape via string formatting\n"
          "jinja2 2.10 GHSA-h5c8-rqwp-cp95 [CVE-2024-22195] fix 3.1.3 sev 5.4 | Jinja vulnerable to HTML attribute injection\n"
          "lodash 4.17.15 GHSA-p6mc-m468-83gw [CVE-2020-8203] fix 4.17.19 sev 7.4 | Prototype Pollution in lodash\n");
    check("its source", osv.empty() ? "" : osv.front().source, "/work/app/requirements.txt");
    const std::vector<VulnHit> pa = vuln_pip_audit(slurp(dir + "/pip-audit.json"), "requirements.txt");
    check("pip-audit's, each advisory once", hits(pa).substr(0, hits(pa).find(" | ")), "jinja2 2.10 PYSEC-2021-66 [GHSA-g3rq-g295-4j3m,CVE-2020-28493,SNYK-PYTHON-JINJA2-1012994] fix 2.11.3");
    std::string ids;
    for (const VulnHit& h : pa) ids += h.name + ":" + h.id + " ";
    check("pip-audit's ids", ids, "jinja2:PYSEC-2021-66 jinja2:PYSEC-2019-217 requests:PYSEC-2018-28 urllib3:PYSEC-2019-133 ");
    check("a bare list (older pip-audit)", std::to_string(vuln_pip_audit("[{\"name\": \"x\", \"version\": \"1\", \"vulns\": [{\"id\": \"PYSEC-1\", \"fix_versions\": [], \"aliases\": [], \"description\": \"d\"}]}]", "r.txt").size()), "1");
    const std::string req = slurp(dir + "/requirements.txt");
    check("Jinja2== is jinja2's line", std::to_string(VulnLines(req).line("jinja2")), "2");
    check("requests[socks]", std::to_string(VulnLines(req).line("requests")), "3");
    check("the first line of one named twice", std::to_string(VulnLines("b==1\na==1\nA==2\n").line("a")), "2");
    check("not there", std::to_string(VulnLines(req).line("numpy")), "0");
    check("a TOML lock", std::to_string(VulnLines("[[package]]\nname = \"zipp\"\n\n[[package]]\nname = \"typing-extensions\"\nversion = \"4\"\n").line("typing_extensions")), "5");
    check("package-lock.json", std::to_string(VulnLines("{\n  \"packages\": {\n    \"node_modules/lodash\": {\n      \"version\": \"4.17.15\"\n").line("lodash")), "3");
    const std::string md = vuln_markdown(osv, "osv-scanner", {"requirements.txt", "web/package-lock.json"});
    check("the page", md.substr(0, md.find("\n## lodash")),
          "# Known-vulnerable packages\n\nChecked by osv-scanner (requirements.txt, web/package-lock.json).\n\n3 advisories in 2 packages.\n\n## jinja2 2.10 (PyPI)\n\n"
          "- [GHSA-462w-v97r-4m45](https://osv.dev/vulnerability/GHSA-462w-v97r-4m45) (CVE-2019-10906, PYSEC-2019-217), severity 8.6: Jinja2 sandbox escape via string formatting. Fixed in 2.10.1.\n"
          "- [GHSA-h5c8-rqwp-cp95](https://osv.dev/vulnerability/GHSA-h5c8-rqwp-cp95) (CVE-2024-22195), severity 5.4: Jinja vulnerable to HTML attribute injection. Fixed in 3.1.3.\n");
    const std::string none = vuln_markdown({}, "pip-audit", {"requirements.txt"});
    check("none", none.substr(none.find("Checked")), "Checked by pip-audit (requirements.txt).\n\nNo known vulnerability in these packages.\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("vulnscan: all passed\n");
    return failed ? 1 : 0;
}
