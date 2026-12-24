// What the servers with pull requests (forgeserver.hpp) do alike: one checked
// out by git alone, for a server without a program of its own that does it
// (Gitea's, Forgejo's) and for a repository on another machine (GitHub's).
#include "forgeserver.hpp"

#include "gitaccess.hpp"

namespace blit {

void pr_checkout_by_git(GitAccess& repo, i64 n, ForgeServer::Done done) {
    const std::string branch = "pr-" + std::to_string(n), tag = "#" + std::to_string(n), head = "refs/blit/pr/" + std::to_string(n);
    const auto said = [](std::string text) { return ForgeFault{text.substr(0, text.find('\n'))}; };
    repo.git_ask({"fetch", "--quiet", "origin", "+refs/pull/" + std::to_string(n) + "/head:" + head}, "Fetch " + tag, [&repo, branch, tag, head, said, done](bool ok, std::string text) {
        if (!ok) return done(said(std::move(text)));
        repo.git_ask({"rev-parse", "--verify", "--quiet", "refs/heads/" + branch}, "Look for " + branch, [&repo, branch, tag, head, said, done](bool there, const std::string&) {
            std::vector<std::string> args = {"switch", "--quiet"};
            if (there) args.push_back(branch);
            else args.insert(args.end(), {"--no-track", "-c", branch, head});
            repo.git_ask(std::move(args), "Switch to " + branch, [&repo, branch, tag, head, there, said, done](bool switched, std::string why) {
                if (!switched) return done(said(std::move(why)));
                if (!there) return done({});
                repo.git_ask({"merge", "--quiet", "--ff-only", head}, "Bring " + branch + " up to date", [branch, tag, done](bool moved, const std::string&) {
                    done(moved ? ForgeFault{} : ForgeFault{branch + " has commits of its own, or was rebased on the server: checked out as it was, not brought up to " + tag});
                });
            });
        });
    });
}

}  // namespace blit
