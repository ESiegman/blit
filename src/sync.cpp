// (sync.hpp)
#include "sync.hpp"

#include <fnmatch.h>

#include "json.hpp"

namespace blit {

namespace {

// A word for sh, in single quotes.
std::string sh_word(std::string_view w) {
    std::string s = "'";
    for (const char c : w) s += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return s + "'";
}

}  // namespace

bool sync_read(std::string_view text, SyncPlan* p, std::string* why) {
    json::Doc d;
    if (!d.parse(std::string(text))) return *why = "not JSON: " + d.error_where(), false;
    const json::Value r = d.root();
    p->host = std::string(r["host"].str());
    p->path = std::string(r["path"].str());
    if (p->host.empty() || p->path.empty()) return *why = "it needs \"host\" (as ssh takes it) and \"path\" (the folder there)", false;
    if (p->host.front() == '-') return *why = "\"host\" can't start with -", false;
    if (r["port"].is_number()) p->port = std::to_string(static_cast<long long>(r["port"].number()));
    else p->port = std::string(r["port"].str());
    if (r["exclude"].is_array()) {
        p->exclude.clear();
        for (const json::Value e : r["exclude"]) p->exclude.emplace_back(e.str());
    }
    p->remove = r["delete"].boolean(false);
    p->on_save = r["on_save"].boolean(true);
    p->build = std::string(r["build"].str());
    p->run = std::string(r["run"].str());
    while (p->path.size() > 1 && p->path.back() == '/') p->path.pop_back();
    return true;
}

std::string sync_ssh(const SyncPlan& p) {
    std::string s = "\"${BLIT_SSH:-ssh}\"";
    if (!p.port.empty()) s += " -p " + sh_word(p.port);
    return s;
}

namespace {

// The folder there, as the remote shell is given it: ~ left for it to expand.
std::string there_word(const std::string& path) {
    if (path == "~") return "~";
    if (path.starts_with("~/")) return "~/" + sh_word(path.substr(2));
    return sh_word(path);
}

// rsync's -e: the ssh (with its port), as one word.
std::string rsync_e(const SyncPlan& p) { return "-e \"${BLIT_SSH:-ssh}" + (p.port.empty() ? std::string() : " -p " + p.port) + "\""; }

}  // namespace

std::string sync_all_command(const SyncPlan& p, const std::string& root) {
    std::string c = "rsync -az --human-readable --itemize-changes";
    if (p.remove) c += " --delete";
    for (const std::string& e : p.exclude) c += " --exclude " + sh_word(e);
    // (The folder made there first: rsync makes only its last level.)
    return sync_ssh(p) + " " + sh_word(p.host) + " " + sh_word("mkdir -p " + there_word(p.path)) + " && " + c + " " + rsync_e(p) + " " + sh_word(root + "/") + " " + sh_word(p.host + ":" + p.path + "/");
}

std::string sync_file_command(const SyncPlan& p, const std::string& root, const std::string& rel) {
    // rsync -R with "root/./rel": rel's folders made there as they are here.
    return sync_ssh(p) + " " + sh_word(p.host) + " " + sh_word("mkdir -p " + there_word(p.path)) + " && rsync -azR " + rsync_e(p) + " " + sh_word(root + "/./" + rel) + " " + sh_word(p.host + ":" + p.path + "/");
}

bool sync_excluded(const SyncPlan& p, std::string_view rel) {
    // Each part of the path, and the whole, against each pattern.
    std::vector<std::string> parts;
    for (size_t a = 0; a <= rel.size();) {
        const size_t b = std::min(rel.find('/', a), rel.size());
        parts.emplace_back(rel.substr(a, b - a));
        a = b + 1;
    }
    for (const std::string& e : p.exclude) {
        std::string pat = e;
        while (!pat.empty() && pat.back() == '/') pat.pop_back();
        if (pat.empty()) continue;
        if (pat.front() == '/') {  // (anchored: from the folder's top)
            if (fnmatch(pat.c_str() + 1, std::string(rel).c_str(), FNM_PATHNAME | FNM_LEADING_DIR) == 0) return true;
            continue;
        }
        for (const std::string& part : parts)
            if (fnmatch(pat.c_str(), part.c_str(), 0) == 0) return true;
        if (fnmatch(pat.c_str(), std::string(rel).c_str(), FNM_PATHNAME) == 0) return true;
    }
    return false;
}

std::string sync_remote_command(const SyncPlan& p, const std::string& root, const std::string& command, bool sync_first) {
    std::string c;
    if (sync_first) c = sync_all_command(p, root) + " >/dev/null && ";
    // (Its output's paths there, as the folder's here: what the Build tab and the problems read.)
    const std::string from = p.path + "/", to = root + "/";
    std::string sed_from, sed_to;
    for (const char ch : from) sed_from += (ch == '|' || ch == '\\' || ch == '.' || ch == '*' || ch == '[' || ch == ']' || ch == '^' || ch == '$') ? std::string("\\") + ch : std::string(1, ch);
    for (const char ch : to) sed_to += (ch == '|' || ch == '\\' || ch == '&') ? std::string("\\") + ch : std::string(1, ch);
    c += "{ " + sync_ssh(p) + " " + sh_word(p.host) + " " + sh_word("cd " + there_word(p.path) + " && " + command) + " 2>&1; echo $? > \"${TMPDIR:-/tmp}/blit-sync.$$\"; } | sed " +
         sh_word("s|" + sed_from + "|" + sed_to + "|g") + "; s=$(cat \"${TMPDIR:-/tmp}/blit-sync.$$\"); rm -f \"${TMPDIR:-/tmp}/blit-sync.$$\"; exit $s";
    return c;
}

}  // namespace blit
