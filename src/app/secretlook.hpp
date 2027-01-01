#pragma once
// The changes looked at for keys and tokens (secretscan.hpp), for a commit
// about to be made and for "Git: Scan the changes for secrets": one look,
// on the machine the repository is on, by blit's rules and by gitleaks'
// where it is installed there, less those the project accepts (accepted.hpp).
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

#include "accepted.hpp"
#include "secretscan.hpp"

namespace blit {

class Vcs;  // (vcs.hpp)

struct SecretLook {
    std::vector<SecretHit> hits;      // those that nothing accepts
    std::vector<SecretHit> accepted;  // (and those an entry does)
    enum Gitleaks : u8 { kNotThere, kUsed, kFailed } gitleaks = kNotThere;  // (its rules used too; it gave no report)
    std::string unread;     // why the changes could not be read ("": they were)
};

// A secret as an entry is held against it.
AcceptedFinding secret_finding(const SecretHit& h);

// `root`: the repository (`dir` on `host`, "" this machine's). `staged`:
// what is staged, or every change; not said: what is staged, else every
// change. Runs programs: on a worker.
SecretLook secret_look(const std::string& host, const std::string& root, const std::string& dir, const Vcs& vcs, std::optional<bool> staged, std::stop_token stop);

}  // namespace blit
