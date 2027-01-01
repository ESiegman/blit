// "Scan the changes for secrets" (secretlook.hpp): what is staged (else
// every change git knows of) looked at for keys and tokens, as a commit's
// changes are; each found in Problems at its line, cut short. One that is no
// secret is accepted with a reason (accepted.hpp) and then left out, here
// and by the question before a commit: by its rule, its file and a hash of
// its text. The text itself is written nowhere.

#include "appsecrets.hpp"

#include <algorithm>

#include "appaccepted.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "secretlook.hpp"
#include "vcs.hpp"

namespace blit {

namespace {

BuildProblem problem(const std::string& root, const SecretHit& h) {
    BuildProblem b;
    b.path = root + "/" + h.path, b.line = h.line, b.severity = 1;
    b.message = "looks like a secret (" + h.rule + "): " + h.shown;
    b.code = h.rule;
    return b;
}

// The secrets that are in the files the entries name, by blit's rules (only
// the changes are scanned: an accepted one may be in no change any more).
std::map<std::string, std::vector<std::string>> named_files(const std::string& root, std::stop_token stop) {
    std::map<std::string, std::vector<std::string>> out;
    if (is_remote(root)) return out;
    for (const Accepted& a : accepted_load(root).list) {
        if (a.kind != Accepted::kSecret || !secret_rule(a.what) || accepted_path(a.where) != a.where || out.contains(a.where) || stop.stop_requested()) continue;
        constexpr u64 kMost = 16u << 20;
        std::string text;
        const bool there = fs_read(root + "/" + a.where, &text, kMost);
        if ((!there && fs_kind(root + "/" + a.where) != 0) || text.size() >= kMost) continue;  // (not read, or not all of it: nothing is known)
        std::vector<std::string>& of = out[a.where];
        for (const SecretHit& h : secret_scan_text(text)) of.push_back(h.rule + " " + h.hash);
    }
    return out;
}

}  // namespace

void SecretsFeature::scan() {
    const std::string root = workspace_.git_root();
    std::string host, dir = root;
    if (root.empty() || (is_remote(root) && !split_remote(root, &host, &dir))) return status_.notify("Scanning for secrets: not in a git repository", 1);
    const Vcs& vcs = repo_.git_vcs();
    // (On a worker: a lockfile or a minified bundle is megabytes of added lines.)
    tasks_.job([this, host, root, dir, &vcs](std::stop_token stop) -> std::function<void()> {
        SecretLook look = secret_look(host, root, dir, vcs, {}, stop);
        return [this, root, look = std::move(look), kept = named_files(root, stop)]() mutable {
            const size_t found = look.hits.size(), accepted = look.accepted.size();
            root_ = root, kept_ = std::move(kept);
            found_ = std::move(look.hits);
            if (!is_remote(root)) found_.insert(found_.end(), look.accepted.begin(), look.accepted.end());  // (see tell)
            tell();
            accepted_tell(panels_);
            if (!look.unread.empty()) return status_.notify("The changes could not be looked at for secrets: " + look.unread, 1);
            const std::string besides = accepted ? "; " + std::to_string(accepted) + " accepted" : "";
            status_.notify((found == 0 ? std::string("No secret in the changes") + (look.gitleaks == SecretLook::kUsed     ? " (gitleaks and blit's rules)"
                                                                                    : look.gitleaks == SecretLook::kFailed ? " (blit's rules; gitleaks gave no report)"
                                                                                                                           : " (blit's rules; gitleaks is not installed)")
                                       : std::to_string(found) + (found == 1 ? " possible secret" : " possible secrets") + " in the changes: see Problems") + besides,
                           found == 0 ? 0 : 1);
        };
    });
}

void SecretsFeature::tell() {
    // (Another machine's repository is read on a worker alone: what was accepted there then is out of it already.)
    const AcceptedStore accepted = is_remote(root_) ? AcceptedStore() : accepted_load(root_);
    std::vector<BuildProblem> problems;
    for (const SecretHit& h : found_)
        if (!accepted.find(secret_finding(h))) problems.push_back(problem(root_, h));
    panels_.problems(&problems_, "Secrets", std::move(problems));
    AcceptedLook look;
    look.root = root_;
    look.use = [this](const Accepted& a) -> AcceptedUse {
        if (a.kind != Accepted::kSecret) return {};
        if (const i64 n = std::ranges::count_if(found_, [&](const SecretHit& h) { return accepted_matches(a, secret_finding(h)); })) return {n, {}};
        const auto file = kept_.find(a.where);
        if (file == kept_.end()) return {};
        const i64 n = std::ranges::count(file->second, a.what + " " + a.words);
        return {n, n ? "" : "that secret is not in " + a.where + " now"};
    };
    look.again = [this] { tell(); };
    accepted_looks().put("Secrets", std::move(look));
}

const SecretHit* SecretsFeature::hit(const BuildProblem& p) const {
    for (const SecretHit& h : found_)
        if (p.code == h.rule && p.line == h.line && p.path == root_ + "/" + h.path && p.message == problem(root_, h).message) return &h;
    return nullptr;
}

bool SecretsFeature::has(const BuildProblem& p) const { return hit(p) != nullptr; }

void SecretsFeature::accept(const BuildProblem& p, std::function<void()> then) {
    const SecretHit* h = hit(p);
    if (!h) return;
    if (is_remote(root_)) return status_.notify("Findings are accepted in a project on this machine", 1);
    Accepted a;
    a.kind = Accepted::kSecret, a.what = h->rule, a.where = accepted_path(h->path), a.words = h->hash;
    accepted_ask(status_, "Why is " + h->shown + " no secret?", [this, a, root = root_, then = std::move(then)](const std::string& reason, const std::string& until) mutable {
        a.reason = reason, a.until = until;
        const u64 now = static_cast<u64>(std::ranges::count_if(found_, [&](const SecretHit& x) { return accepted_matches(a, secret_finding(x)); }));
        accepted_keep(status_, root, a, now, [this, a, then = std::move(then)](const std::string& file) {
            tell();
            accepted_tell(panels_);
            then();
            status_.notify("Accepted: " + a.what + " in " + a.where + " (" + file + ")");
        });
    }, AskKeep::kNever,  // (what is typed may have the secret in it)
    [hash = a.words](const std::string& reason) { return std::string(secret_said(reason, hash) ? "Not accepted: the reason has a secret in it, and it would be written down" : ""); });
}

}  // namespace blit
