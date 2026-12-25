// "Scan the changes for secrets" (secretlook.hpp): what is staged (else
// every change git knows of) looked at for keys and tokens, as a commit's
// changes are; each found in Problems at its line, cut short.

#include "appsecrets.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "remote.hpp"
#include "secretlook.hpp"
#include "vcs.hpp"

namespace blit {

void SecretsFeature::scan() {
    const std::string root = workspace_.git_root();
    std::string host, dir = root;
    if (root.empty() || (is_remote(root) && !split_remote(root, &host, &dir))) return status_.notify("Scanning for secrets: not in a git repository", 1);
    const Vcs& vcs = repo_.git_vcs();
    // (On a worker: a lockfile or a minified bundle is megabytes of added lines.)
    tasks_.job([this, host, root, dir, &vcs](std::stop_token stop) -> std::function<void()> {
        SecretLook look = secret_look(host, root, dir, vcs, {}, stop);
        std::vector<BuildProblem> problems;
        for (const SecretHit& h : look.hits) {
            BuildProblem b;
            b.path = root + "/" + h.path, b.line = h.line, b.severity = 1;
            b.message = "looks like a secret (" + h.rule + "): " + h.shown;
            b.code = h.rule;
            problems.push_back(std::move(b));
        }
        return [this, problems = std::move(problems), unread = std::move(look.unread), leaks = look.gitleaks] mutable {
            const size_t found = problems.size();
            panels_.problems(&problems_, "Secrets", std::move(problems));
            if (!unread.empty()) return status_.notify("The changes could not be looked at for secrets: " + unread, 1);
            status_.notify(found == 0 ? std::string("No secret in the changes") + (leaks == SecretLook::kUsed     ? " (gitleaks and blit's rules)"
                                                                                               : leaks == SecretLook::kFailed ? " (blit's rules; gitleaks gave no report)"
                                                                                                                              : " (blit's rules; gitleaks is not installed)")
                                      : std::to_string(found) + (found == 1 ? " possible secret" : " possible secrets") + " in the changes: see Problems",
                           found == 0 ? 0 : 1);
        };
    });
}

}  // namespace blit
