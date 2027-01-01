#include "secretlook.hpp"

#include <algorithm>
#include <utility>

#include "datafile.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "shell.hpp"
#include "vcs.hpp"

namespace blit {

namespace {

constexpr u32 kMostMs = 10'000;

// What a commit would take, as a diff; false and why. (git diff, or jj's,
// read straight, not through a login shell; in a folder not trusted, with
// what keeps its own git settings from running anything: git.hpp.)
bool read_changes(const std::string& host, const std::string& root, const std::string& dir, const Vcs& vcs, bool staged, std::stop_token stop, std::string* diff, std::string* why) {
    std::string err, not_run;
    int code = 0;
    diff->clear();
    if (!engine_capture(host, vcs.uncommitted(root, dir, staged), "", kMostMs, stop, diff, &err, &code, &not_run)) return *why = not_run.empty() ? std::string("it was stopped") : not_run, false;
    if (code != 0) return *why = err.empty() ? std::string(vcs.name()) + " diff failed" : gitui::why_failed(err), false;
    return true;
}

// gitleaks' findings in the same changes, put into `look`. (Its report holds
// the secrets whole: a file of the user's alone, a new name each time, taken
// away however it ends. Its git is given what blit's is, in its environment.
// An older gitleaks has "protect" and no "git".)
void ask_gitleaks(const std::string& host, const std::string& root, const std::string& dir, bool staged, std::stop_token stop, SecretLook* look) {
    const std::string args = std::string(staged ? " --staged" : "") + " --no-banner --exit-code 0 -f json -r \"$f\"";
    const std::string script = git_guard_sh(root) + "command -v gitleaks >/dev/null 2>&1 || exit 127; cd " + sh_word(dir) +
                               " && f=$(mktemp \"${TMPDIR:-/tmp}/blit-XXXXXXXX\") || exit 1; trap 'rm -f \"$f\"' EXIT; trap 'exit 1' HUP INT TERM; "
                               "{ gitleaks git --pre-commit" + args + " . || gitleaks protect" + args + "; } >/dev/null 2>&1 && cat \"$f\"";
    std::string report, err, why;
    int code = 0;
    if (engine_capture(host, {"sh", "-c", script}, "", kMostMs, stop, &report, &err, &code, &why) && code == 127) return;
    look->gitleaks = code == 0 && report.find_first_not_of(" \n") != std::string::npos ? SecretLook::kUsed : SecretLook::kFailed;
    for (SecretHit& h : secret_gitleaks(report))
        secret_add(&look->hits, std::move(h));
}

}  // namespace

AcceptedFinding secret_finding(const SecretHit& h) { return {Accepted::kSecret, h.rule, h.path, h.hash, h.line}; }

SecretLook secret_look(const std::string& host, const std::string& root, const std::string& dir, const Vcs& vcs, std::optional<bool> staged, std::stop_token stop) {
    SecretLook look;
    std::string diff;
    bool index = staged.value_or(vcs.staging());
    if (!read_changes(host, root, dir, vcs, index, stop, &diff, &look.unread)) return look;
    if (!staged && index && diff.empty()) {
        index = false;
        if (!read_changes(host, root, dir, vcs, index, stop, &diff, &look.unread)) return look;
    }
    look.hits = secret_scan_diff(diff);
    if (vcs.staging()) ask_gitleaks(host, root, dir, index, stop, &look);  // (it reads Git's changes alone)
    if (look.hits.empty()) return look;
    const AcceptedStore accepted = accepted_load(root);
    std::vector<SecretHit> left;
    for (SecretHit& h : look.hits) (accepted.find(secret_finding(h)) ? look.accepted : left).push_back(std::move(h));
    look.hits = std::move(left);
    return look;
}

}  // namespace blit
