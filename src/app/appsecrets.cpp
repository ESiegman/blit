// "Scan the changes for secrets" (secretscan.hpp): what is staged (else
// every change git knows of) looked at for keys and tokens, by gitleaks
// where it is installed and by blit's own rules in any case; each found in
// Problems at its line, cut short.

#include <cstdlib>

#include <unistd.h>

#include "appsecrets.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "secretscan.hpp"
#include "remote.hpp"

namespace blit {

void SecretsFeature::scan() {
    const std::string root = workspace_.git_root();
    if (root.empty() || is_remote(root)) return status_.notify("Scanning for secrets: a git repository on this machine", 1);
    // (gitleaks' report holds the secrets whole: a file of the user's alone,
    // a new name each time, taken away once read.)
    std::string err;
    (void)fs_mkdirs(cache_dir(), &err);  // (what is made in it says if this failed)
    std::string report = cache_dir() + "/gitleaks-XXXXXX";
    const int fd = ::mkstemp(report.data());
    if (fd < 0) return status_.notify("Scanning for secrets: no file for gitleaks' report in " + cache_dir(), 1);
    ::close(fd);
    // (In a folder not trusted, with what keeps its own git settings from
    // running anything, git.hpp: on blit's git, and for the git gitleaks
    // runs, in git's environment too.)
    std::string git = "git";
    const std::vector<std::string> guard = git_guard("git", root);
    for (const std::string& w : guard) git += " " + sh_word(w);
    const std::string env = git_guard_sh(root);
    // (gitleaks looks at the same changes: what is staged, or with nothing
    // staged, what is not.)
    const std::string cmd = env + "if " + git + " diff --cached --quiet; then staged=; " + git + " diff HEAD -U0 --no-color --no-ext-diff --no-textconv; else staged=--staged; " + git +
                            " diff --cached -U0 --no-color --no-ext-diff --no-textconv; fi; "
                            "if command -v gitleaks >/dev/null 2>&1; then "
                            "{ gitleaks git --pre-commit $staged --no-banner --exit-code 0 -f json -r " + sh_word(report) + " . || "
                            "gitleaks protect $staged --no-banner --exit-code 0 -f json -r " + sh_word(report) + "; } >/dev/null 2>&1; echo '@@blit-gitleaks' >&2; fi";
    tasks_.host_run({}, {"sh", "-c", cmd}, root, [this, root, report](int, const std::string& diff, const std::string& errs) {
        // (The diff looked at, and gitleaks' report read, on a worker: a
        // lockfile or a minified bundle is megabytes of added lines.)
        const bool leaks = errs.find("@@blit-gitleaks") != std::string::npos;
        tasks_.job([this, root, report, diff, leaks](std::stop_token) -> std::function<void()> {
            std::vector<SecretHit> hits = secret_scan_diff(diff);
            // (gitleaks' report read, and taken away, whether or not it ran.)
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
            return [this, problems = std::move(problems), found = hits.size(), leaks] mutable {
                panels_.problems(&problems_, "Secrets", std::move(problems));
                status_.notify(found == 0 ? std::string("No secret in the changes") + (leaks ? " (gitleaks and blit's rules)" : " (blit's rules; gitleaks is not installed)")
                                      : std::to_string(found) + (found == 1 ? " possible secret" : " possible secrets") + " in the changes: see Problems",
                           found == 0 ? 0 : 1);
            };
        });
    });
}

}  // namespace blit
