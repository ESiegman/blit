// "Scan the changes for secrets" (secretscan.hpp): what is staged (else
// every change git knows of) looked at for keys and tokens, by gitleaks
// where it is installed and by blit's own rules in any case; each found in
// Problems at its line, cut short.

#include "app.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "secretscan.hpp"

namespace blit {

void App::secret_scan_show() {
    const std::string root = git_root();
    if (root.empty() || is_remote(root)) return notify("Scanning for secrets: a git repository on this machine", 1);
    const std::string report = cache_dir() + "/gitleaks.json";
    std::string err;
    fs_mkdirs(cache_dir(), &err);
    fs_write(report, "", &err);
    const std::string cmd = "if git diff --cached --quiet; then git diff HEAD -U0 --no-color --no-ext-diff; else git diff --cached -U0 --no-color --no-ext-diff; fi; "
                            "if command -v gitleaks >/dev/null 2>&1; then "
                            "{ gitleaks git --pre-commit --staged --no-banner --exit-code 0 -f json -r '" + report + "' . || "
                            "gitleaks protect --staged --no-banner --exit-code 0 -f json -r '" + report + "'; } >/dev/null 2>&1; echo '@@blit-gitleaks' >&2; fi";
    host_run({}, {"sh", "-c", cmd}, root, [this, root, report](int, const std::string& diff, const std::string& errs) {
        // (The diff looked at, and gitleaks' report read, on a worker: a
        // lockfile or a minified bundle is megabytes of added lines.)
        const bool leaks = errs.find("@@blit-gitleaks") != std::string::npos;
        cpp_job([root, report, diff, leaks](std::stop_token) -> std::function<void(App&)> {
            std::vector<SecretHit> hits = secret_scan_diff(diff);
            if (leaks) {
                std::string json;
                fs_read(report, &json, 16u << 20);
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
            return [problems = std::move(problems), found = hits.size(), leaks](App& app) mutable {
                if (!app.secret_problems_) app.secret_problems_ = app.next_doc_id_++;
                app.build_crashes(app.secret_problems_, "Secrets", std::move(problems));
                app.notify(found == 0 ? std::string("No secret in the changes") + (leaks ? " (gitleaks and blit's rules)" : " (blit's rules; gitleaks is not installed)")
                                      : std::to_string(found) + (found == 1 ? " possible secret" : " possible secrets") + " in the changes: see Problems",
                           found == 0 ? 0 : 1);
            };
        });
    });
}

}  // namespace blit
