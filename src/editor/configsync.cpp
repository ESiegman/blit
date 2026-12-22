// blit's configuration in a git repository, in words (configsync.hpp).
#include "configsync.hpp"

#include "git.hpp"

namespace blit {

ConfigSync config_sync_of(const GitStatus& st, const std::string& root) {
    ConfigSync s;
    s.repo = st.repo;
    if (!s.repo) return s;
    s.root = root;
    s.branch = st.branch;
    s.upstream = st.upstream;
    s.compared = !st.upstream.empty() && st.compared;
    if (s.compared) s.ahead = st.ahead, s.behind = st.behind;
    s.changed = st.entries.size();
    return s;
}

std::string config_sync_word(const ConfigSync& s, bool arrows) {
    if (!s.repo) return {};
    std::string out;
    if (s.changed) out += " " + std::to_string(s.changed) + " changed";
    const char* comma = out.empty() ? "" : ",";
    if (s.ahead && arrows) out += " \xE2\x86\x91" + std::to_string(s.ahead);
    else if (s.ahead) out += comma + (" " + std::to_string(s.ahead)) + " to push", comma = ",";
    if (s.behind && arrows) out += " \xE2\x86\x93" + std::to_string(s.behind);
    else if (s.behind) out += comma + (" " + std::to_string(s.behind)) + " to pull";
    if (out.empty()) out = s.compared ? " in sync" : " committed";
    return "config:" + out;
}

std::string config_sync_said(const ConfigSync& s, const std::string& root) {
    if (!s.repo) return "blit's configuration is not in a git repository";
    std::string out = "blit's configuration is in " + root + (s.branch.empty() ? " (no branch checked out)" : " (" + s.branch + ")") + ": ";
    out += !s.changed ? "everything is committed" : std::to_string(s.changed) + (s.changed == 1 ? " file is" : " files are") + " not committed";
    if (s.compared) {
        if (!s.ahead && !s.behind) out += ", level with " + s.upstream;
        if (s.ahead) out += ", " + std::to_string(s.ahead) + (s.ahead == 1 ? " commit" : " commits") + " to push to " + s.upstream;
        if (s.behind) out += ", " + std::to_string(s.behind) + (s.behind == 1 ? " commit" : " commits") + " to pull" + (s.ahead ? "" : " from " + s.upstream);
        out += " (as last fetched)";
    } else if (!s.upstream.empty()) {
        out += ". " + s.upstream + ", which it follows, is not known here: fetch it to compare";
    } else if (!s.branch.empty()) {
        out += ". " + s.branch + " follows no branch on a server, so there is nothing to compare it with";
    }
    return out;
}

}  // namespace blit
