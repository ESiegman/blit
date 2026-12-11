// "Scan the changes for secrets" (secretscan.hpp): what is staged (else
// every change git knows of) looked at for keys and tokens, by gitleaks
// where it is installed and by blit's own rules in any case; each found in
// Problems at its line, cut short.

#include <cstdlib>

#include <unistd.h>

#include "app.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "secretscan.hpp"

namespace blit {

void App::secret_scan_show() {
    const std::string root = git_root();
    if (root.empty() || is_remote(root)) return notify("Scanning for secrets: a git repository on this machine", 1);
    // (gitleaks' report holds the secrets whole: a file of the user's alone,
    // a new name each time, taken away once read.)
    std::string err;
    fs_mkdirs(cache_dir(), &err);
    std::string report = cache_dir() + "/gitleaks-XXXXXX";
    const int fd = ::mkstemp(report.data());
    if (fd < 0) return notify("Scanning for secrets: no file for gitleaks' report in " + cache_dir(), 1);
    ::close(fd);
    // (In a folder not trusted, with what keeps its own git settings from
    // running anything, git.hpp: on blit's git, and for the git gitleaks
    // runs, in git's environment too.)
    std::string git = "git", env;
    const std::vector<std::string> guard = git_guard("git", root);
    for (const std::string& w : guard) git += " " + sh_word(w);
    int n = 0;
    for (size_t i = 0; i + 1 < guard.size(); i += 2, ++n) {
        const size_t eq = guard[i + 1].find('=');
        env += "GIT_CONFIG_KEY_" + std::to_string(n) + "=" + sh_word(guard[i + 1].substr(0, eq)) + " GIT_CONFIG_VALUE_" + std::to_string(n) + "=" +
               sh_word(eq == std::string::npos ? std::string() : guard[i + 1].substr(eq + 1)) + " ";
    }
    if (n) env = "export GIT_CONFIG_COUNT=" + std::to_string(n) + " " + env + "; ";
    const std::string cmd = env + "if " + git + " diff --cached --quiet; then " + git + " diff HEAD -U0 --no-color --no-ext-diff --no-textconv; else " + git +
                            " diff --cached -U0 --no-color --no-ext-diff --no-textconv; fi; "
                            "if command -v gitleaks >/dev/null 2>&1; then "
                            "{ gitleaks git --pre-commit --staged --no-banner --exit-code 0 -f json -r " + sh_word(report) + " . || "
                            "gitleaks protect --staged --no-banner --exit-code 0 -f json -r " + sh_word(report) + "; } >/dev/null 2>&1; echo '@@blit-gitleaks' >&2; fi";
    host_run({}, {"sh", "-c", cmd}, root, [this, root, report](int, const std::string& diff, const std::string& errs) {
        std::vector<SecretHit> hits = secret_scan_diff(diff);
        const bool leaks = errs.find("@@blit-gitleaks") != std::string::npos;
        std::string json;
        if (leaks) fs_read(report, &json, 16u << 20);
        ::unlink(report.c_str());
        if (leaks) {
            for (SecretHit& h : secret_gitleaks(json))
                if (std::ranges::none_of(hits, [&](const SecretHit& o) { return o.path == h.path && o.line == h.line; })) hits.push_back(std::move(h));
        }
        std::vector<BuildProblem> problems;
        for (const SecretHit& h : hits) {
            BuildProblem b;
            b.path = root + "/" + h.path, b.line = h.line, b.severity = 1;
            b.message = "looks like a secret (" + h.rule + "): " + h.shown;
            b.code = h.rule;
            problems.push_back(std::move(b));
        }
        if (!secret_problems_) secret_problems_ = next_doc_id_++;
        build_crashes(secret_problems_, "Secrets", std::move(problems));
        notify(hits.empty() ? std::string("No secret in the changes") + (leaks ? " (gitleaks and blit's rules)" : " (blit's rules; gitleaks is not installed)")
                            : std::to_string(hits.size()) + (hits.size() == 1 ? " possible secret" : " possible secrets") + " in the changes: see Problems",
               hits.empty() ? 0 : 1);
    });
}

}  // namespace blit
