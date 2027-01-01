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
    const std::string npm =
        "{\n"                                               // 1
        "  \"packages\": {\n"                               // 2
        "    \"\": {\n"                                     // 3
        "      \"dependencies\": {\n"                       // 4
        "        \"lodash\": \"^4.17.21\"\n"                // 5
        "      }\n"                                         // 6
        "    },\n"                                          // 7
        "    \"node_modules/lodash\": {\n"                  // 8
        "      \"version\": \"4.17.21\",\n"                 // 9
        "    },\n"                                          // 10
        "    \"node_modules/a/node_modules/lodash\": {\n"   // 11
        "      \"version\": \"4.17.15\",\n"                 // 12
        "    },\n"                                          // 13
        "    \"node_modules/a/node_modules/@b/c\": {\n"     // 14
        "      \"version\": \"1.0.0\",\n";                  // 15
    const auto at = [](const std::string& text, const char* name, const char* version) { return std::to_string(VulnLines(text).line(name, version)); };
    check("the copy of the version it is of", at(npm, "lodash", "4.17.15") + " " + at(npm, "lodash", "4.17.21"), "11 8");
    check("of no version there: the first installed", at(npm, "lodash", "3.0.0") + " " + at(npm, "lodash", ""), "8 8");
    check("one only inside another", at(npm, "@b/c", "1.0.0"), "14");
    check("npm's older lockfile", at("{\n\"dependencies\": {\n\"a\": {\n\"version\": \"1.0.0\",\n\"requires\": {\n\"b\": \"2.0.0\"\n},\n\"b\": {\n\"version\": \"2.0.0\"\n", "b", "2.0.0"), "8");
    const std::string gradle = "# This is a Gradle generated file\ncom.google.guava:failureaccess:1.0.1=compileClasspath\ncom.google.guava:guava:30.0-jre=runtimeClasspath\ncom.google.guava:guava:31.1-jre=compileClasspath\nempty=\n";
    check("gradle.lockfile", at(gradle, "com.google.guava:guava", "31.1-jre") + " " + at(gradle, "com.google.guava:guava", "") + " " + at(gradle, "guava", ""), "4 3 0");
    check("pom.xml", at("<dependency>\n  <groupId>org.x</groupId>\n  <artifactId>y</artifactId>\n  <version>1.2</version>\n</dependency>\n", "org.x:y", "1.2"), "3");
    check("yarn.lock", at("lodash@^4.17.0, lodash@^4.17.15:\n  version \"4.17.15\"\n\nlodash@^3:\n  version \"3.10.1\"\n", "lodash", "3.10.1"), "4");
    check("pnpm's", at("packages:\n\n  lodash@3.10.1:\n    resolution: {}\n\n  '@b/c@1.0.0':\n    resolution: {}\n", "@b/c", "1.0.0"), "6");
    check("two versions pinned in one file", at("x==1.0\nx==2.0 ; python_version > '3'\n", "x", "2.0"), "2");
    const std::string md = vuln_markdown(osv, "osv-scanner", {"requirements.txt", "web/package-lock.json"});
    check("the page", md.substr(0, md.find("\n## lodash")),
          "# Known-vulnerable packages\n\nChecked by osv-scanner (requirements.txt, web/package-lock.json).\n\n3 advisories in 2 packages.\n\n## jinja2 2.10 (PyPI)\n\n"
          "- [GHSA-462w-v97r-4m45](https://osv.dev/vulnerability/GHSA-462w-v97r-4m45) (CVE-2019-10906, PYSEC-2019-217), severity 8.6: Jinja2 sandbox escape via string formatting. Fixed in 2.10.1.\n"
          "- [GHSA-h5c8-rqwp-cp95](https://osv.dev/vulnerability/GHSA-h5c8-rqwp-cp95) (CVE-2024-22195), severity 5.4: Jinja vulnerable to HTML attribute injection. Fixed in 3.1.3.\n");
    std::string row;
    for (const VulnHit& h : osv) row += std::string(vuln_high(h) ? "E " : "W ") + vuln_message(h) + "\n";
    check("the rows: high and critical are errors, the score in each", row,
          "E jinja2 2.10: GHSA-462w-v97r-4m45 (CVE-2019-10906), severity 8.6, Jinja2 sandbox escape via string formatting; fixed in 2.10.1\n"
          "W jinja2 2.10: GHSA-h5c8-rqwp-cp95 (CVE-2024-22195), severity 5.4, Jinja vulnerable to HTML attribute injection; fixed in 3.1.3\n"
          "E lodash 4.17.15: GHSA-p6mc-m468-83gw (CVE-2020-8203), severity 7.4, Prototype Pollution in lodash; fixed in 4.17.19\n");
    check("no severity given: a warning with none", pa.empty() ? "" : (vuln_high(pa[0]) ? "E " : "W ") + vuln_message(pa[0]).substr(0, 47), "W jinja2 2.10: PYSEC-2021-66 (CVE-2020-28493), Th");
    const auto worded = vuln_osv(R"({"results":[{"packages":[{"package":{"name":"x","version":"1"},"vulnerabilities":[{"id":"GHSA-1","database_specific":{"severity":"CRITICAL"}}],"groups":[{"ids":["GHSA-1"],"max_severity":""}]}]}]})");
    check("no score, but the advisory's own word", worded.empty() ? "" : (vuln_high(worded[0]) ? "E " : "W ") + vuln_message(worded[0]), "E x 1: GHSA-1, severity critical; no fixed version known");
    check("the packages pip-audit looked at", list(vuln_pip_packages(R"({"dependencies":[{"name":"x","version":"1","vulns":[]},{"name":"y","skip_reason":"not on PyPI"}]})")), "x");
    const std::string some = vuln_markdown({osv.at(1)}, "osv-scanner", {}, {{osv.at(0), "no *template* here", "2027-06-30"}});
    check("the accepted ones apart", some.substr(some.find("\n1 advisory")),
          "\n1 advisory in 1 package.\n\n## jinja2 2.10 (PyPI)\n\n"
          "- [GHSA-h5c8-rqwp-cp95](https://osv.dev/vulnerability/GHSA-h5c8-rqwp-cp95) (CVE-2024-22195), severity 5.4: Jinja vulnerable to HTML attribute injection. Fixed in 3.1.3.\n"
          "\n## Accepted\n\n1 advisory is accepted, and not in Problems.\n\n"
          "- jinja2 2.10, [GHSA-462w-v97r-4m45](https://osv.dev/vulnerability/GHSA-462w-v97r-4m45) (CVE-2019-10906, PYSEC-2019-217), severity 8.6: Jinja2 sandbox escape via string formatting. Fixed in 2.10.1. "
          "Accepted until 2027-06-30: no \\*template\\* here\n");
    const std::string none = vuln_markdown({}, "pip-audit", {"requirements.txt"});
    check("none", none.substr(none.find("Checked")), "Checked by pip-audit (requirements.txt).\n\nNo known vulnerability in these packages.\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("vulnscan: all passed\n");
    return failed ? 1 : 0;
}
