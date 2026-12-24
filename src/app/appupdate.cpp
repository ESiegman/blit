// Updates: the latest release on GitHub looked for (at the start and then
// hourly, once a day at most, with updates.check; or with "Check for
// updates"), and, if it is newer than this blit, fetched, its SHA-256
// checked against the .sha256 published beside it, its minisign signature
// (.minisig2, minisign 2.0's SLH-DSA, or .minisig, its Ed25519: beside it
// too) checked against the release key built into
// this blit (sign.hpp; a build without one, as a build from the sources
// is, goes by the SHA-256 alone), and put in place of this
// one: blit.app in its folder (the new one unpacked beside it, then the two
// swapped), the AppImage (written beside it, then renamed over it), or the
// folder the installer unpacked the tarball as (packaging/install.sh: the
// new one unpacked beside it, then the two swapped). The new blit is the
// one that starts next time. Nothing of it waits on the main thread: curl,
// the sum and the swap are programs run apart (script_run).
//
// A blit put where it was meant to be updated (by the installer, an
// AppImage, blit.app in an Applications folder) is updated without asking,
// with updates.auto on (as it is unless turned off); any other blit.app (one
// built here) is asked about first, at the start with a toast's button
// rather than a box in the way. A blit installed some other way (a
// build of the program alone) is only told of it. One that came in a package
// (package.hpp) never looks by itself: updating it is its package manager's,
// which "Check for updates" says.
//
// BLIT_UPDATES_URL names another place to ask (the tests: a file:// one),
// BLIT_UPDATE_TARGET another blit to replace (and one meant to be), and
// BLIT_UPDATE_VERSION another version for this one.
#include <SDL3/SDL.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "appupdate.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "json.hpp"
#include "package.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "sign.hpp"
#include "wake.hpp"

#ifndef BLIT_VERSION
#define BLIT_VERSION "0.0.0"
#endif

namespace blit {

namespace {

// What curl may fetch an update by: https; and file:// only where
// BLIT_UPDATES_URL names another place to ask (the tests').
const char* update_protocols() { return std::getenv("BLIT_UPDATES_URL") && *std::getenv("BLIT_UPDATES_URL") ? "=https,file" : "=https"; }

constexpr i64 kDaySeconds = 24 * 60 * 60;
constexpr Uint32 kHourMs = 60 * 60 * 1000;

// The version this run has already put in place (it starts next time): not
// fetched again by the next day's look.
std::string g_installed;

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}

std::string latest_url() {
    const std::string own = env("BLIT_UPDATES_URL");
    return own.empty() ? "https://api.github.com/repos/ESiegman/blit/releases/latest" : own;
}

// Whether version a comes after `than`, as semver orders them: "1.2.3"
// (a "v" in front, and a "+build" after, left out) by its numbers; then a
// pre-release ("-rc.1") before the release, and two of them by their
// dot-separated words in turn (numbers as numbers and before any other
// word, which go in ASCII order; fewer words first, the rest the same).
bool newer(std::string_view a, std::string_view than) {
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

// This blit's version, as the updates see it.
std::string running() {
    const std::string own = env("BLIT_UPDATE_VERSION");
    return own.empty() ? std::string(BLIT_VERSION) : own;
}

std::string folder_of(const std::string& p) {
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? std::string(".") : s == 0 ? std::string("/") : p.substr(0, s);
}

bool is_dir(const std::string& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// A path with its links followed (itself if it is not there).
std::string real(const std::string& p) {
    char buf[PATH_MAX];
    return ::realpath(p.c_str(), buf) ? std::string(buf) : p;
}

// What the installer (packaging/install.sh) listed as KEY ("app", "prefix")
// in blit's data folder: where it put blit.
std::string installed(std::string_view key) {
    std::string text, why;
    if (!fs_read_whole(grammar_dir() + "/installed", &text, &why, 1 << 16, {})) return {};
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string_view line(text.data() + at, nl - at);
        if (line.size() > key.size() && line.starts_with(key) && line[key.size()] == '=') return std::string(line.substr(key.size() + 1));
        at = nl + 1;
    }
    return {};
}

// The blit this one would be replaced as: its blit.app, its AppImage, or
// the installer's folder (empty: installed some other way), and whether it
// was put there to be updated (else it is asked about first).
struct Target {
    std::string path;
    bool meant = false;
};

Target target() {
    if (package_info()) return {};  // (first: APPIMAGE may be left from another program's AppImage that started this blit)
    if (std::string own = env("BLIT_UPDATE_TARGET"); !own.empty()) return {own, true};
    const char* base = SDL_GetBasePath();
    const std::string b = base ? base : "";
#if defined(__APPLE__)
    const size_t app = b.find(".app/");
    if (app == std::string::npos) return {};
    std::string where = b.substr(0, app + 4);
    const std::string listed = installed("app");
    const bool meant = (!listed.empty() && real(where) == real(listed)) || folder_of(where).ends_with("/Applications");
    return {where, meant};
#else
    if (std::string image = env("APPIMAGE"); !image.empty()) return {image, true};
    const std::string prefix = installed("prefix");
    if (!prefix.empty() && !b.empty() && real(b) == real(prefix + "/bin")) return {prefix, true};
    return {};
#endif
}

// The processor in the names of a Linux release's files (packaging/linux/build.sh).
#if defined(__aarch64__) && !defined(__APPLE__)
constexpr const char* kReleaseCpu = "aarch64";
#else
constexpr const char* kReleaseCpu = "x86_64";
#endif

// The release's file for it.
std::string asset_for(const std::string& where, const std::string& version) {
    if (where.ends_with(".app")) return "blit-" + version + "-macos-arm64.zip";
    if (is_dir(where)) return "blit-" + version + "-linux-" + kReleaseCpu + ".tar.gz";
    return "blit-" + version + "-" + kReleaseCpu + ".AppImage";
}

// What a program said, its first line (for a toast).
std::string said(const std::string& err, const std::string& out) {
    const std::string& s = err.empty() ? out : err;
    std::string line = s.substr(0, s.find('\n'));
    return line.empty() ? std::string("it failed") : line;
}

// A SHA-256 as shasum or a .sha256 gives it: the first word, in lower case
// (hex in upper case is the same sum).
std::string sum_of(std::string_view s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos) return {};
    const size_t b = s.find_first_of(" \t\r\n", a);
    std::string out(s.substr(a, b == std::string_view::npos ? std::string_view::npos : b - a));
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string stamp_path() { return grammar_dir() + "/update-checked"; }

}  // namespace

UpdateFeature::~UpdateFeature() { timer_stop(); }

void UpdateFeature::timer_stop() {
    if (timer_) SDL_RemoveTimer(timer_);
    timer_ = 0;
}

std::string UpdateFeature::version() { return BLIT_VERSION; }

// What this blit is, for `blit --version`, --info and About blit: its
// version, its kind of build, the system and processor it was built for,
// and the compiler.
std::string UpdateFeature::build_line() {
    std::string out = "blit " + version();
#if BLIT_DEV
    out += " (Debug build)";
#endif
#if defined(__APPLE__)
    out += " \xC2\xB7 macOS";
#elif defined(__linux__)
    out += " \xC2\xB7 Linux";
#elif defined(_WIN32)
    out += " \xC2\xB7 Windows";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    out += " arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    out += " x86_64";
#endif
#if defined(__clang__)
    out += " \xC2\xB7 Clang " + std::to_string(__clang_major__) + "." + std::to_string(__clang_minor__);
#elif defined(__GNUC__)
    out += " \xC2\xB7 GCC " + std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__);
#endif
    if (const PackageInfo& p = package_info()) out += " \xC2\xB7 " + p.kind + " package";
    return out;
}

// The latest release asked about: by the user (asked: told either way), or
// at the start and each hour after (at most once a day, the day counted
// from the last answer, and only with updates.check on). Returns at once:
// curl answers on a job of its own.
void UpdateFeature::check(bool asked) {
    if (!asked) {
        if (!workspace_.config().update_check || package_info()) return;
#if BLIT_DEV
        if (env("BLIT_UPDATES_URL").empty()) return;  // (a build of one's own is not replaced by a release)
#endif
        // (A blit left open for days looks again: each hour, the stamp says whether a day has passed.)
        if (!timer_)
            timer_ = SDL_AddTimer(
                kHourMs,
                [](void*, SDL_TimerID, Uint32 interval) -> Uint32 {
                    post_wake(Wake::kUpdate);
                    return interval;
                },
                nullptr);
        std::string last;
        std::string why;
        if (fs_read_whole(stamp_path(), &last, &why, 64, {}) && std::time(nullptr) - std::atoll(last.c_str()) < kDaySeconds) return;
    }
    if (busy_) {
        if (asked) status_.notify("Already looking for an update");
        return;
    }
    busy_ = true;
    SDL_CreateDirectory(grammar_dir().c_str());
    scripts_.script_run({"curl", "-fsSL", "--proto", update_protocols(), "--max-time", "30", "-H", "Accept: application/vnd.github+json", latest_url()}, grammar_dir(),
               [this, asked](int code, const std::string& out, const std::string& err) {
                   busy_ = false;
                   if (code != 0) {
                       if (asked) status_.notify("Could not ask for the latest release: " + said(err, out), 2);
                       return;  // (no stamp: asked again within the hour, the network back by then)
                   }
                   json::Doc doc;
                   if (!doc.parse(out)) return asked ? status_.notify("The answer about the latest release was not JSON", 2) : void();
                   const std::string now = std::to_string(static_cast<long long>(std::time(nullptr)));
                   SDL_SaveFile(stamp_path().c_str(), now.data(), now.size());
                   const std::string tag(doc.root()["tag_name"].str());
                   const std::string version = tag.starts_with('v') ? tag.substr(1) : tag;
                   if (version.empty() || !newer(version, running())) {
                       if (asked) status_.notify("blit " + running() + " is the latest");
                       return;
                   }
                   if (version == g_installed) {
                       if (asked) status_.notify("blit " + version + " is installed: it starts next time");
                       return;
                   }
                   if (const PackageInfo& p = package_info())
                       return status_.notify("blit " + version + " is out (this one is " + running() + "): it came in a package (" + p.kind + "), so your package manager updates it");
                   const Target t = target();
                   const std::string& where = t.path;
                   if (where.empty()) return status_.notify("blit " + version + " is out (this one is " + running() + ")");
                   const std::string want = asset_for(where, version);
                   std::string url, sum, sig, sig_other;
                   // (The signature of the built-in key's kind, .minisig2 or .minisig; the other name if that is all there is.)
                   SignKey key;
                   std::string why;
                   const std::string suffix = sign_key_read(release_key(), &key, &why) ? sign_suffix(key) : ".minisig2";
                   for (const json::Value a : doc.root()["assets"]) {
                       const std::string name(a["name"].str());
                       if (name == want) url = std::string(a["browser_download_url"].str());
                       if (name == want + ".sha256") sum = std::string(a["browser_download_url"].str());
                       if (name == want + suffix) sig = std::string(a["browser_download_url"].str());
                       else if (name == want + ".minisig" || name == want + ".minisig2") sig_other = std::string(a["browser_download_url"].str());
                   }
                   if (sig.empty()) sig = sig_other;
                   if (url.empty() || sum.empty()) return status_.notify("blit " + version + " is out, with no " + want + " (and its .sha256) to install", 1);
                   // (A blit with the release key takes only a signed release: one
                   // without a signature is not even fetched.)
                   if (!release_key().empty() && sig.empty()) return status_.notify("blit " + version + " is out, but " + want + " is not signed: not installed", 2);
                   if (t.meant && workspace_.config().update_auto) return fetch(version, where, url, sum, sig);
                   const std::string question = "blit " + version + " is out (this one is " + running() + ")";
                   if (asked) {
                       if (status_.confirm(question + ". Install it? It starts next time.", "Install")) fetch(version, where, url, sum, sig);
                       return;
                   }
                   // (At the start, nothing in the way: a toast whose button installs it.)
                   status_.notify_act(question, 0, "Install", [this, version, where, url, sum, sig] {
                       if (!busy_) fetch(version, where, url, sum, sig);
                   });
               });
}

void UpdateFeature::tick() {
    if (workspace_.config().update_check) check(false);
}

// The release's file, its sum and its signature fetched (into blit's data
// folder), the sum checked, the signature checked, then put in place.
void UpdateFeature::fetch(const std::string& version, const std::string& where, const std::string& url, const std::string& sum, const std::string& sig) {
    const std::string dir = grammar_dir() + "/update";
    SDL_CreateDirectory(dir.c_str());
    const std::string file = dir + "/" + url.substr(url.find_last_of('/') + 1);
    // (An earlier fetch's signature is never taken for this one's; this one's keeps its name's suffix.)
    SDL_RemovePath((file + ".minisig").c_str());
    SDL_RemovePath((file + ".minisig2").c_str());
    const std::string sig_file = file + (sig.ends_with(".minisig2") ? ".minisig2" : ".minisig");
    busy_ = true;
    status_.notify("Fetching blit " + version + "\xE2\x80\xA6");
    std::vector<std::string> argv = {"curl", "-fsSL", "--proto", update_protocols(), "--max-time", "600", "-o", file, url, "-o", file + ".sha256", sum};
    if (!sig.empty()) argv.insert(argv.end(), {"-o", sig_file, sig});
    scripts_.script_run(std::move(argv), dir,
               [this, version, where, file](int code, const std::string& out, const std::string& err) {
                   if (code != 0) {
                       busy_ = false;
                       return status_.notify("Could not fetch blit " + version + ": " + said(err, out), 2);
                   }
#if defined(__APPLE__)
                   std::vector<std::string> sum_argv = {"shasum", "-a", "256", file};
#else
                   std::vector<std::string> sum_argv = {"sha256sum", file};
#endif
                   scripts_.script_run(std::move(sum_argv), folder_of(file), [this, version, where, file](int summed, const std::string& said, const std::string&) {
                       std::string want, why;
                       (void)fs_read_whole(file + ".sha256", &want, &why, 4096, {});  // (not there: left empty, which is said below)
                       if (summed != 0 || sum_of(said).empty() || sum_of(said) != sum_of(want)) {
                           busy_ = false;
                           SDL_RemovePath(file.c_str());
                           return status_.notify("blit " + version + " came with the wrong SHA-256: not installed", 2);
                       }
                       verified(version, where, file);
                   });
               });
}

// The fetched file's signature checked (by this blit's program, run apart:
// --verify-release, which reads the file through) against the release key
// built in, and signed for this very file (its name, so an older release's
// cannot pass for it); then put in place. A blit built without the key
// goes by the SHA-256 alone.
void UpdateFeature::verified(const std::string& version, const std::string& where, const std::string& file) {
    if (release_key().empty()) return install(version, where, file);
    const std::string name = file.substr(file.find_last_of('/') + 1);
    scripts_.script_run({program_path(), "--verify-release", file, name}, folder_of(file), [this, version, where, file](int code, const std::string& out, const std::string& err) {
        if (code != 0) {
            busy_ = false;
            SDL_RemovePath(file.c_str());
            return status_.notify("blit " + version + "'s signature is not good (" + said(err, out) + "): not installed", 2);
        }
        install(version, where, file);
    });
}

// The checked file put in place of the blit there, by a few lines of sh
// (rm -rf and mv, which follow no links): blit.app unpacked beside it and
// the two swapped, the old one put back if the new one cannot go in; the
// installer's folder the same, from the tarball; an AppImage copied beside
// it, made a program, and renamed over it.
void UpdateFeature::install(const std::string& version, const std::string& where, const std::string& file) {
    const std::string folder = folder_of(where);
    if (::access(folder.c_str(), W_OK) != 0) {
        busy_ = false;
        return status_.notify("blit " + version + " is fetched, but " + folder + " cannot be written to: it is in " + file, 2);
    }
    const char* app_swap =
        "fresh=\"$(dirname \"$1\")/.blit-update\"; old=\"$(dirname \"$1\")/.blit-old.app\"; "
        "rm -rf \"$fresh\" \"$old\" && mkdir \"$fresh\" && ditto -x -k \"$2\" \"$fresh\" || exit 1; "
        "new=$(ls -d \"$fresh\"/*.app | head -1); [ -d \"$new\" ] || { rm -rf \"$fresh\"; echo 'no app in it' >&2; exit 1; }; "
        "mv \"$1\" \"$old\" || exit 1; "
        "mv \"$new\" \"$1\" || { mv \"$old\" \"$1\"; exit 1; }; "
        "rm -rf \"$old\" \"$fresh\"";
    // (The folder is replaced whole, so only one of blit's own: with the
    // marker the installer writes, or named blit and laid out as a release
    // is, from before the marker. Never ~/.local or /usr/local, which an
    // older installer's --dir could have listed. The same test as the
    // installer's ours().)
    const char* dir_swap =
        "m=share/blit/installed-by-blit; "
        "if [ ! -f \"$1/$m\" ] && ! { [ \"$(basename \"$1\")\" = blit ] && [ -x \"$1/bin/blit\" ] && [ -f \"$1/share/blit/install.sh\" ]; }; then "
        "echo \"$1 is not a folder of blit's own (it may hold other files), so it is not replaced; install blit again into a folder of its own\" >&2; exit 1; fi; "
        "fresh=\"$1.blit-update\"; old=\"$1.blit-old\"; "
        "rm -rf \"$fresh\" \"$old\" && mkdir \"$fresh\" && tar -xzf \"$2\" -C \"$fresh\" || exit 1; "
        "new=''; for d in \"$fresh\"/blit-*; do [ -x \"$d/bin/blit\" ] && new=$d; done; "
        "[ -n \"$new\" ] || { rm -rf \"$fresh\"; echo 'no blit in it' >&2; exit 1; }; "
        "mkdir -p \"$new/share/blit\" && echo \"This folder is blit's own: its installer and its updates replace it whole, and blit --uninstall takes it out. Keep nothing else in it.\" >\"$new/$m\" || exit 1; "
        "mv \"$1\" \"$old\" || exit 1; "
        "mv \"$new\" \"$1\" || { mv \"$old\" \"$1\"; exit 1; }; "
        "rm -rf \"$old\" \"$fresh\"";
    const char* file_swap =
        "fresh=\"$(dirname \"$1\")/.blit-update.AppImage\"; "
        "cp \"$2\" \"$fresh\" && chmod 755 \"$fresh\" && mv -f \"$fresh\" \"$1\" || { rm -f \"$fresh\"; exit 1; }";
    const char* swap = where.ends_with(".app") ? app_swap : is_dir(where) ? dir_swap : file_swap;
    scripts_.script_run({"/bin/sh", "-c", swap, "sh", where, file}, folder,
               [this, version, file](int code, const std::string& out, const std::string& err) {
                   busy_ = false;
                   if (code != 0) return status_.notify("blit " + version + " could not be put in place: " + said(err, out), 2);
                   g_installed = version;
                   SDL_RemovePath(file.c_str());
                   SDL_RemovePath((file + ".sha256").c_str());
                   status_.notify("blit " + version + " is installed: it starts next time");
               });
}

}  // namespace blit

namespace blit {

// ---------------------------------------------------------------- the manual, the keys, About

// blit's own manual (docs/*.md): where it was put beside the program
// (share/blit/manual on Linux, blit.app's Resources/manual), else the
// sources' (a build of one's own); "" if none is here.
std::string UpdateFeature::manual_dir() {
    std::vector<std::string> dirs;
    if (const char* e = std::getenv("BLIT_MANUAL_DIR"); e && *e) dirs.emplace_back(e);  // (for the tests)
    std::string self = program_path();
    if (const size_t slash = self.rfind('/'); slash != std::string::npos) {
        self.resize(slash);
        dirs.push_back(self + "/../share/blit/manual");
        dirs.push_back(self + "/../Resources/manual");
        dirs.push_back(self + "/manual");
    }
#if defined(BLIT_SOURCE_DOCS)
    dirs.emplace_back(BLIT_SOURCE_DOCS);
#endif
    for (const std::string& d : dirs)
        if (fs_kind(d + "/manual.md") == 1) return d;
    return {};
}

// A page of the manual ("" its first page, "commands" the keys, "git"
// ...) in the Markdown preview, beside its text. With no manual here, the
// page on GitHub, in the browser.
void UpdateFeature::manual_open(const std::string& page) {
    const std::string name = page.empty() ? std::string("manual") : page;
    const std::string dir = manual_dir();
    if (dir.empty()) {
        panels_.open_url("https://github.com/ESiegman/blit/blob/main/docs/" + name + ".md");
        return status_.notify("blit's manual is not beside this blit: its page is opening in the browser");
    }
    const std::string path = dir + "/" + name + ".md";
    if (fs_kind(path) != 1) return status_.notify("The manual has no page called \"" + name + "\"", 1);
    if (!docs_.open_file(path.c_str(), true)) return;
    docs_.front_doc()->read_only = true;  // (blit's own pages: read, not changed)
    pages_.md_view_beside(false);
    status_.redraw();
}

// :help, :help TOPIC: the manual's page of that name ("git", "editing"),
// else the first page with a heading that has the words (its place), else
// its first page, saying so.
void UpdateFeature::manual_help(const std::string& topic) {
    if (topic.empty()) return manual_open({});
    std::string want = topic;
    for (char& c : want) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string dir = manual_dir();
    if (dir.empty()) return manual_open({});
    if (fs_kind(dir + "/" + want + ".md") == 1) return manual_open(want);
    std::vector<std::string> pages;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && e.name.ends_with(".md")) pages.push_back(e.name);
    std::ranges::sort(pages);
    for (const std::string& f : pages) {
        std::string text;
        if (!fs_read(dir + "/" + f, &text)) continue;
        u32 line = 1;
        for (size_t at = 0; at < text.size(); ++line) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            if (text[at] == '#' || (text.compare(at, 2, "**") == 0)) {
                std::string l = text.substr(at, nl - at);
                for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (l.find(want) != std::string::npos) {
                    if (!docs_.go_to(dir + "/" + f, line, 0)) return;
                    docs_.front_doc()->read_only = true;
                    pages_.md_view_beside(false);
                    return;
                }
            }
            at = nl + 1;
        }
    }
    status_.notify("Nothing in the manual on \"" + topic + "\": its first page instead (Search the documentation\xE2\x80\xA6 looks in other projects' documentation)");
    manual_open({});
}

// What this blit is: its version and build, where its manual is; with a
// button that copies it, for a bug report.
void UpdateFeature::about_show() {
    const std::string dir = manual_dir();
    const std::string text = build_line() + "\nThe manual: " + (dir.empty() ? std::string("https://github.com/ESiegman/blit/tree/main/docs") : dir) +
                             "\nOpen the manual and Show the keys open it from here; blit --doctor prints this and more for a bug report.";
    status_.notify_act(text, 0, "Copy", [this, text] {
        input_.clip_put(text);
        status_.notify("Copied what this blit is");
    });
}

}  // namespace blit
