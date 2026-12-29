// The updater's versions, channels, skipped versions and kept copy (updatekeep.hpp).
#include "updatekeep.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>

#include "json.hpp"

namespace blit {

bool version_newer(std::string_view a, std::string_view than) {
    struct Version {
        std::vector<long> core;
        std::vector<std::string_view> pre;
    };
    auto parse = [](std::string_view v) {
        if (!v.empty() && (v.front() == 'v' || v.front() == 'V')) v.remove_prefix(1);
        v = v.substr(0, v.find('+'));
        Version out;
        const size_t dash = v.find('-');
        const std::string_view core = v.substr(0, dash);
        for (size_t at = 0; at <= core.size();) {
            size_t dot = core.find('.', at);
            if (dot == std::string_view::npos) dot = core.size();
            out.core.push_back(std::strtol(std::string(core.substr(at, dot - at)).c_str(), nullptr, 10));
            at = dot + 1;
        }
        while (out.core.size() < 3) out.core.push_back(0);
        if (dash != std::string_view::npos)
            for (size_t at = dash + 1; at <= v.size();) {
                size_t dot = v.find('.', at);
                if (dot == std::string_view::npos) dot = v.size();
                out.pre.push_back(v.substr(at, dot - at));
                at = dot + 1;
            }
        return out;
    };
    auto numeric = [](std::string_view w) { return !w.empty() && std::ranges::all_of(w, [](char c) { return c >= '0' && c <= '9'; }); };
    const Version x = parse(a), y = parse(than);
    if (x.core != y.core) return x.core > y.core;
    if (x.pre.empty() || y.pre.empty()) return x.pre.empty() && !y.pre.empty();  // (the release after its pre-releases)
    for (size_t i = 0; i < x.pre.size() && i < y.pre.size(); ++i) {
        const std::string_view p = x.pre[i], q = y.pre[i];
        if (p == q) continue;
        const bool pn = numeric(p), qn = numeric(q);
        if (pn && qn) {  // (as numbers, of any length)
            const std::string_view m = p.substr(std::min(p.find_first_not_of('0'), p.size())), n = q.substr(std::min(q.find_first_not_of('0'), q.size()));
            if (m == n) continue;
            return m.size() != n.size() ? m.size() > n.size() : m > n;
        }
        if (pn != qn) return qn;
        return p > q;
    }
    return x.pre.size() > y.pre.size();
}

bool version_preview(std::string_view v) { return v.substr(0, v.find('+')).find('-') != std::string_view::npos; }

bool releases_read(std::string_view json, std::vector<Release>* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return false;
    auto one = [&](const json::Value& r) {
        std::string_view tag = r["tag_name"].str();
        if (tag.starts_with('v')) tag.remove_prefix(1);
        if (tag.empty() || tag.front() < '0' || tag.front() > '9' || r["draft"].boolean()) return;
        Release rel;
        rel.version = tag;
        rel.preview = r["prerelease"].boolean() || version_preview(tag);
        for (const json::Value a : r["assets"]) rel.files.push_back({std::string(a["name"].str()), std::string(a["browser_download_url"].str())});
        out->push_back(std::move(rel));
    };
    if (doc.root().is_array())
        for (const json::Value r : doc.root()) one(r);
    else one(doc.root());
    return true;
}

const Release* release_newest(const std::vector<Release>& all, std::string_view channel) {
    const Release* best = nullptr;
    for (const Release& r : all)
        if ((!r.preview || channel == "preview") && (!best || version_newer(r.version, best->version))) best = &r;
    return best;
}

// Each line of a text, without its end.
template <class F>
static void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        if (nl > at) f(text.substr(at, nl - at));
        at = nl + 1;
    }
}

bool skips_have(std::string_view text, std::string_view version) {
    bool have = false;
    each_line(text, [&](std::string_view l) { have = have || l == version; });
    return have;
}

std::string skips_without(std::string_view text, std::string_view version) {
    std::string out;
    each_line(text, [&](std::string_view l) {
        if (l != version) out.append(l) += '\n';
    });
    return out;
}

std::string skips_with(std::string_view text, std::string_view version) { return skips_without(text, version).append(version) + "\n"; }

bool kept_read(std::string_view about, KeptBlit* out) {
    KeptBlit k;
    k.apart = false;
    each_line(about, [&](std::string_view l) {
        const size_t eq = l.find('=');
        if (eq == std::string_view::npos) return;
        const std::string_view key = l.substr(0, eq), v = l.substr(eq + 1);
        if (key == "version") k.version = v;
        else if (key == "of") k.of = v;
        else if (key == "now") k.now = v;
        else if (key == "apart") k.apart = v == "1";
    });
    if (k.version.empty() || k.of.empty()) return false;
    *out = std::move(k);
    return true;
}

std::string kept_text(const KeptBlit& k) { return "version=" + k.version + "\nof=" + k.of + "\nnow=" + k.now + "\n" + (k.apart ? "apart=1\n" : ""); }

std::string bundle_of(std::string_view base) {
    const size_t app = base.rfind(".app/");
    if (app == std::string_view::npos || app == 0 || base[app - 1] == '/' || !base.substr(app + 5).starts_with("Contents/")) return {};
    return std::string(base.substr(0, app + 4));
}

namespace {

// (A folder is replaced whole, so only one of blit's own: a bundle with
// blit in it, or one with the marker the installer writes, or named blit and laid out as a
// release is, from before the marker. Never ~/.local or /usr/local, which
// an older installer's --dir could have listed. The same test as the
// installer's ours().)
constexpr const char* kOurs =
    "m=share/blit/installed-by-blit; "
    "case \"$1\" in *.app) "
    "if [ -e \"$1\" ] && [ ! -f \"$1/Contents/MacOS/blit\" ]; then echo \"$1 is not blit's own app, so it is not replaced\" >&2; exit 1; fi ;; *) "
    "if [ -d \"$1\" ] && [ ! -f \"$1/$m\" ] && ! { [ \"$(basename \"$1\")\" = blit ] && [ -x \"$1/bin/blit\" ] && [ -f \"$1/share/blit/install.sh\" ]; }; then "
    "echo \"$1 is not a folder of blit's own (it may hold other files), so it is not replaced; install blit again into a folder of its own\" >&2; exit 1; fi ;; esac; ";

// keep OLD DIR ABOUT: OLD moved into DIR as its copy, in place of the one
// there. (ABOUT is written last: without it there is no copy to go back to.)
constexpr const char* kKeep =
    "keep() { "
    "if [ -n \"$2\" ]; then "
    "mkdir -p \"$2\" && rm -rf \"$2/new\" && mv \"$1\" \"$2/new\" && rm -rf \"$2/about\" \"$2/copy\" && mv \"$2/new\" \"$2/copy\" && printf '%s' \"$3\" >\"$2/about\" "
    "|| { rm -rf \"$1\" \"$2/new\"; echo 'not kept'; }; "
    "else rm -rf \"$1\"; fi; }; ";

// list APP: a blit.app put in place is told to LaunchServices (Spotlight's and
// the Dock's list of apps), so that it is the one listed, and at once. Never
// a failure: the Mac finds it by itself, later.
constexpr const char* kList =
    "list() { "
    "r=${BLIT_LSREGISTER:-/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister}; "
    "case \"$1\" in *.app) [ ! -x \"$r\" ] || \"$r\" -f \"$1\" >/dev/null 2>&1 || true ;; esac; }; ";

}  // namespace

// By a few lines of sh (rm -rf and mv, which follow no links): blit.app
// unpacked in $TMPDIR, brought beside it and the two swapped, the old one put
// back if the new one cannot go in (and what an update cut short had left
// beside it, under the names blit 1.0.0 used, taken away); the installer's
// folder unpacked beside it from the tarball, and swapped the same; an
// AppImage copied beside it, made a program, and renamed over it.
std::vector<std::string> update_install_argv(const std::string& where, const std::string& file, const std::string& keep_dir, const KeptBlit& kept) {
    const char* app_swap =
        "d=$(dirname \"$1\"); fresh=\"$d/.blit-update\"; old=\"$d/.blit-old\"; "
        "rm -rf \"$fresh\" \"$old\" \"$d/.blit-old.app\" && tmp=$(mktemp -d \"${TMPDIR:-/tmp}/blit-update.XXXXXX\") || exit 1; "
        "trap 'rm -rf \"$tmp\"' EXIT; "
        "ditto -x -k \"$2\" \"$tmp\" || exit 1; "
        "new=$(ls -d \"$tmp\"/*.app | head -1); [ -d \"$new\" ] || { echo 'no app in it' >&2; exit 1; }; "
        "mv \"$new\" \"$tmp/new\" && mv \"$tmp/new\" \"$fresh\" || { rm -rf \"$fresh\"; exit 1; }; "
        "mv \"$1\" \"$old\" || { rm -rf \"$fresh\"; exit 1; }; "
        "mv \"$fresh\" \"$1\" || { mv \"$old\" \"$1\"; rm -rf \"$fresh\"; exit 1; }; "
        "keep \"$old\" \"$3\" \"$4\"; list \"$1\"";
    const char* dir_swap =
        "fresh=\"$1.blit-update\"; old=\"$1.blit-old\"; "
        "rm -rf \"$fresh\" \"$old\" && mkdir \"$fresh\" && tar -xzf \"$2\" -C \"$fresh\" || exit 1; "
        "new=''; for d in \"$fresh\"/blit-*; do [ -x \"$d/bin/blit\" ] && new=$d; done; "
        "[ -n \"$new\" ] || { rm -rf \"$fresh\"; echo 'no blit in it' >&2; exit 1; }; "
        "mkdir -p \"$new/share/blit\" && echo \"This folder is blit's own: its installer and its updates replace it whole, and blit --uninstall takes it out. Keep nothing else in it.\" >\"$new/$m\" || exit 1; "
        "mv \"$1\" \"$old\" || exit 1; "
        "mv \"$new\" \"$1\" || { mv \"$old\" \"$1\"; exit 1; }; "
        "keep \"$old\" \"$3\" \"$4\"; rm -rf \"$fresh\"";
    const char* file_swap =
        "fresh=\"$(dirname \"$1\")/.blit-update.AppImage\"; old=\"$(dirname \"$1\")/.blit-old.AppImage\"; "
        "cp \"$2\" \"$fresh\" && chmod 755 \"$fresh\" || { rm -f \"$fresh\"; exit 1; }; "
        "rm -rf \"$old\"; [ -z \"$3\" ] || cp -p \"$1\" \"$old\" || rm -f \"$old\"; "
        "mv -f \"$fresh\" \"$1\" || { rm -f \"$fresh\" \"$old\"; exit 1; }; "
        "keep \"$old\" \"$3\" \"$4\"";
    struct stat st{};
    const bool dir = ::stat(where.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    const std::string script = std::string(kOurs) + kKeep + kList + (where.ends_with(".app") ? app_swap : dir ? dir_swap : file_swap);
    return {"/bin/sh", "-c", script, "sh", where, file, keep_dir, kept_text(kept)};
}

std::vector<std::string> update_back_argv(const std::string& where, const std::string& keep_dir, const KeptBlit& kept) {
    // (The kept one is brought beside it first, which is all that may take
    // time where the two folders are on different disks; then the swap.)
    const char* back =
        "[ -e \"$2/copy\" ] || { echo 'the kept copy is gone' >&2; exit 1; }; "
        "fresh=\"$(dirname \"$1\")/.blit-back\"; old=\"$(dirname \"$1\")/.blit-old\"; "
        "rm -rf \"$fresh\" \"$old\" && mv \"$2/copy\" \"$fresh\" || exit 1; "
        "if [ -d \"$1\" ]; then mv \"$1\" \"$old\"; else cp -p \"$1\" \"$old\"; fi || { rm -f \"$old\"; mv \"$fresh\" \"$2/copy\"; exit 1; }; "
        "mv -f \"$fresh\" \"$1\" || { [ -e \"$1\" ] || mv \"$old\" \"$1\"; rm -rf \"$old\"; mv \"$fresh\" \"$2/copy\"; exit 1; }; "
        "rm -f \"$2/about\"; keep \"$old\" \"$2\" \"$3\"; list \"$1\"";
    return {"/bin/sh", "-c", std::string(kOurs) + kKeep + kList + back, "sh", where, keep_dir, kept_text(kept)};
}

std::vector<std::string> update_list_argv(const std::string& where) { return {"/bin/sh", "-c", std::string(kList) + "list \"$1\"", "sh", where}; }

}  // namespace blit
