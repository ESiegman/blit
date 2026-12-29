// Updates: the newest release of updates.channel on GitHub looked for (at the start and then
// hourly, once a day at most, with updates.check; or with "Check for
// updates"), and, if it is newer than this blit, fetched, its SHA-256
// checked against the .sha256 published beside it, its minisign signature
// (.minisig2, minisign 2.0's SLH-DSA, or .minisig, its Ed25519: beside it
// too) checked against the release key built into
// this blit (sign.hpp; a build without one, as a build from the sources
// is, goes by the SHA-256 alone), and put in place of this
// one: blit.app in its folder (the new one brought beside it, then the two
// swapped), the AppImage (written beside it, then renamed over it), or the
// folder the installer unpacked the tarball as (packaging/install.sh: the
// new one unpacked beside it, then the two swapped). The new blit is the
// one that starts next time. Nothing of it waits on the main thread: curl,
// the sum and the swap are programs run apart (script_run).
//
// The blit replaced is kept in blit's data folder (previous/), and "Go back
// to the blit before" (or blit --go-back, for one that no longer opens its
// window) swaps the two, with no network. The version gone back from is
// skipped, as one is by "Skip this update": not offered again (the file
// updates-skipped). Every channel's files are checked the same way.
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
// BLIT_UPDATES_URL names another place to ask (the tests: a file:// one; the
// preview channel's list is the releases.json beside it),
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
#include "package.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "sign.hpp"
#include "updatekeep.hpp"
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
std::string g_next;

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}

std::string latest_url() {
    const std::string own = env("BLIT_UPDATES_URL");
    return own.empty() ? "https://api.github.com/repos/ESiegman/blit/releases/latest" : own;
}

// Every release, pre-releases too (the newest hundred, the agents' among them).
std::string list_url() {
    const std::string own = env("BLIT_UPDATES_URL");
    return own.empty() ? "https://api.github.com/repos/ESiegman/blit/releases?per_page=100" : own.substr(0, own.find_last_of('/') + 1) + "releases.json";
}

// This blit's version, as the updates see it.
std::string running() {
    const std::string own = env("BLIT_UPDATE_VERSION");
    return own.empty() ? std::string(BLIT_VERSION) : own;
}

std::string folder_of(const std::string& p) { return path_dir(p).empty() ? "." : std::string(path_dir(p)); }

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
    std::string where = bundle_of(b);
    if (where.empty()) return {};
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

// When a release was last looked for, and on which channel (one just
// chosen is looked at without waiting for the next day).
std::string stamp_path() { return grammar_dir() + "/update-checked"; }

std::string small_file(const std::string& path) {
    std::string text, why;
    if (!fs_read_whole(path, &text, &why, 1 << 16, {})) return {};
    return text;
}

std::string skips_path() { return grammar_dir() + "/updates-skipped"; }
bool skipped(const std::string& version) { return skips_have(small_file(skips_path()), version); }
bool skip_put(const std::string& version, bool skip) {
    const std::string have = small_file(skips_path());
    const std::string text = skip ? skips_with(have, version) : skips_without(have, version);
    std::string err;
    return text == have || (fs_mkdirs(grammar_dir(), &err) && fs_write(skips_path(), text, &err));
}

// The blit kept from before the last update.
std::string keep_dir() { return grammar_dir() + "/previous"; }

// What going back would do: the blit kept put at `where`, and `left` (the
// one there now) kept in its place. False, and why, if there is none.
struct Back {
    std::string where;
    KeptBlit kept;
    std::string left;
};
bool back_plan(Back* out, std::string* why) {
    if (const PackageInfo& p = package_info())
        return *why = "This blit came in a package (" + p.kind + "): an older one is your package manager's to put back", false;
    out->where = target().path;
    if (out->where.empty()) return *why = "This blit was not put in place by its installer, so it keeps no earlier one", false;
    if (!kept_read(small_file(keep_dir() + "/about"), &out->kept) || fs_kind(keep_dir() + "/copy") == 0)
        return *why = "No earlier blit is kept: one is each time blit updates itself", false;
    if (real(out->kept.of) != real(out->where)) return *why = "The earlier blit kept is " + out->kept.of + "'s, not " + out->where + "'s", false;
    const std::string folder = folder_of(out->where);
    if (::access(folder.c_str(), W_OK) != 0) return *why = folder + " cannot be written to", false;
    // (An update put in place since this blit started: that is what is there.)
    out->left = running() == out->kept.version && !out->kept.now.empty() ? out->kept.now : running();
    return true;
}
std::vector<std::string> back_argv(const Back& b) { return update_back_argv(b.where, keep_dir(), {b.left, b.where, b.kept.version}); }
// Gone back: the one left is not offered again (where it is the newer: going
// back a second time is how to have it again).
std::string back_done(const Back& b) {
    g_next = b.kept.version;
    const bool skip = version_newer(b.left, b.kept.version);
    bool ok = skip_put(b.kept.version, false);
    if (skip) ok = skip_put(b.left, true) && ok;
    std::string text = "blit " + b.kept.version + " is back: it starts next time";
    if (skip) text += ok ? ", and " + b.left + " is not offered again" : ". " + skips_path() + " could not be written, so " + b.left + " will be offered again";
    return text;
}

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

// The newest release of the channel asked about: by the user (told either
// way), to be skipped, or at the start and each hour after (at most once a
// day, the day counted from the last answer, and only with updates.check
// on). Returns at once: curl answers on a job of its own.
void UpdateFeature::check(Ask why) {
    const std::string channel = workspace_.config().update_channel;
    if (why == Ask::kItself) {
        list_again();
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
        const std::string last = small_file(stamp_path());
        const size_t space = last.find(' ');
        const std::string on = space == std::string::npos ? "stable" : last.substr(space + 1);
        if (!last.empty() && on == channel && std::time(nullptr) - std::atoll(last.c_str()) < kDaySeconds) return;
    }
    if (busy_) {
        if (why != Ask::kItself) status_.notify("Already looking for an update");
        return;
    }
    busy_ = true;
    SDL_CreateDirectory(grammar_dir().c_str());
    // (The list, then the latest too: the list's first hundred may have only
    // the agents' releases in it.)
    std::vector<std::string> urls;
    if (channel == "preview") urls.push_back(list_url());
    urls.push_back(latest_url());
    look(why, channel, std::move(urls), {});
}

// Each address asked in turn, its releases added to `got`; then found().
void UpdateFeature::look(Ask why, const std::string& channel, std::vector<std::string> urls, std::vector<Release> got) {
    const std::string url = urls.front();
    urls.erase(urls.begin());
    scripts_.script_run({"curl", "-fsSL", "--proto", update_protocols(), "--max-time", "30", "-H", "Accept: application/vnd.github+json", url}, grammar_dir(),
               [this, why, channel, urls = std::move(urls), got = std::move(got)](int code, const std::string& out, const std::string& err) mutable {
                   const bool asked = why != Ask::kItself;
                   // (No full release yet, which GitHub answers with a 404: the previews alone.)
                   const bool none = code == 22 && !got.empty();
                   if (code != 0 && !none) {
                       busy_ = false;
                       if (asked) status_.notify("Could not ask for the latest release: " + said(err, out), 2);
                       return;  // (no stamp: asked again within the hour, the network back by then)
                   }
                   if (!none && !releases_read(out, &got)) {
                       busy_ = false;
                       return asked ? status_.notify("The answer about the latest release was not JSON", 2) : void();
                   }
                   if (!urls.empty()) return look(why, channel, std::move(urls), std::move(got));
                   busy_ = false;
                   const std::string now = std::to_string(static_cast<long long>(std::time(nullptr))) + " " + channel;
                   SDL_SaveFile(stamp_path().c_str(), now.data(), now.size());
                   found(why, channel, got);
               });
}

// The channel's releases known: its newest installed, offered, told of or
// skipped, if it is newer than the blit that starts next time.
void UpdateFeature::found(Ask why, const std::string& channel, const std::vector<Release>& got) {
    const bool asked = why != Ask::kItself;
    const Release* newest = release_newest(got, channel);
    const std::string version = newest ? newest->version : "";
    if (!version.empty() && version == g_next) {
        if (asked) status_.notify("blit " + version + " is installed: it starts next time" + (why == Ask::kSkip ? " (\"Go back to the blit before\" takes it out again)" : ""));
        return;
    }
    if (version.empty() || !version_newer(version, g_next.empty() ? running() : g_next)) {
        if (!asked) return;
        if (channel == "stable" && version_preview(running()) && !version.empty() && version != running())
            return status_.notify("blit " + running() + " is a preview, newer than the latest stable release (" + version + "): it stays until a stable one passes it");
        return status_.notify("blit " + running() + " is the latest");
    }
    // (A package's versions are its package manager's: nothing skipped or put in place here.)
    if (const PackageInfo& p = package_info())
        return status_.notify("blit " + version + " is out (this one is " + running() + "): it came in a package (" + p.kind + "), so your package manager updates it" +
                              (why == Ask::kSkip ? ", or holds it back" : ""));
    if (why == Ask::kSkip) {
        if (!skip_put(version, true)) return status_.notify("Could not write " + skips_path() + ": blit " + version + " is not skipped", 2);
        return status_.notify("blit " + version + " is skipped: the release after it is offered");
    }
    if (skipped(version)) {
        if (asked)
            status_.notify_act("blit " + version + " is the latest, and skipped (this one is " + running() + ")", 0, "Stop skipping it", [this, version] {
                if (!skip_put(version, false)) return status_.notify("Could not write " + skips_path(), 2);
                check(Ask::kUser);
            });
        return;
    }
    const Target t = target();
    const std::string& where = t.path;
    if (where.empty()) return status_.notify("blit " + version + " is out (this one is " + running() + ")");
    const std::string want = asset_for(where, version);
    std::string url, sum, sig, sig_other;
    // (The signature of the built-in key's kind, .minisig2 or .minisig; the other name if that is all there is.)
    SignKey key;
    std::string bad;
    const std::string suffix = sign_key_read(release_key(), &key, &bad) ? sign_suffix(key) : ".minisig2";
    for (const ReleaseFile& f : newest->files) {
        if (f.name == want) url = f.url;
        if (f.name == want + ".sha256") sum = f.url;
        if (f.name == want + suffix) sig = f.url;
        else if (f.name == want + ".minisig" || f.name == want + ".minisig2") sig_other = f.url;
    }
    if (sig.empty()) sig = sig_other;
    if (url.empty() || sum.empty()) return status_.notify("blit " + version + " is out, with no " + want + " (and its .sha256) to install", 1);
    // (A blit with the release key takes only a signed release, on every
    // channel: one without a signature is not even fetched.)
    if (!release_key().empty() && sig.empty()) return status_.notify("blit " + version + " is out, but " + want + " is not signed: not installed", 2);
    if (t.meant && workspace_.config().update_auto) return fetch(version, where, url, sum, sig);
    const std::string question = "blit " + version + " is out (this one is " + running() + ")";
    if (asked) {
        if (status_.confirm(question + ". Install it? It starts next time.", "Install")) return fetch(version, where, url, sum, sig);
        return status_.notify_act("blit " + version + " is not installed", 0, "Skip this version", [this, version] {
            if (!skip_put(version, true)) return status_.notify("Could not write " + skips_path(), 2);
            status_.notify("blit " + version + " is skipped: the release after it is offered");
        });
    }
    // (At the start, nothing in the way: a toast whose button installs it.)
    status_.notify_act(question, 0, "Install", [this, version, where, url, sum, sig] {
        if (!busy_ && !skipped(version)) fetch(version, where, url, sum, sig);
    });
}

void UpdateFeature::tick() {
    if (workspace_.config().update_check) check(Ask::kItself);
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

// The checked file put in place of the blit there (updatekeep.hpp), which
// is kept to go back to: unless that is an update put in place since this
// blit started, and never started itself (the one running is kept already).
void UpdateFeature::install(const std::string& version, const std::string& where, const std::string& file) {
    const std::string folder = folder_of(where);
    if (::access(folder.c_str(), W_OK) != 0) {
        busy_ = false;
        return status_.notify("blit " + version + " is fetched, but " + folder + " cannot be written to: it is in " + file, 2);
    }
    KeptBlit had;
    const bool there = kept_read(small_file(keep_dir() + "/about"), &had) && had.of == where && had.version == running() && version_newer(had.now, had.version) && fs_kind(keep_dir() + "/copy") != 0;
    const std::string left = there || g_next.empty() ? running() : g_next;
    scripts_.script_run(update_install_argv(where, file, there ? "" : keep_dir(), {left, where, version}), folder,
               [this, version, file, there, had](int code, const std::string& out, const std::string& err) {
                   busy_ = false;
                   if (code != 0) return status_.notify("blit " + version + " could not be put in place: " + said(err, out), 2);
                   g_next = version;
                   if (there) {  // (what is there now, for going back from it)
                       std::string bad;
                       (void)fs_write(keep_dir() + "/about", kept_text({had.version, had.of, version, had.apart}), &bad);
                   }
                   SDL_RemovePath(file.c_str());
                   SDL_RemovePath((file + ".sha256").c_str());
                   status_.notify("blit " + version + " is installed: it starts next time" + (out.starts_with("not kept") ? ". The one before could not be kept to go back to" : ""));
               });
}

// The copy kept by an update that blit 1.0.0 made, let go by the Mac's list
// of apps, where it is a second blit (updatekeep.hpp). Once: its note then
// says so.
void UpdateFeature::list_again() {
    KeptBlit had;
    if (busy_ || !kept_read(small_file(keep_dir() + "/about"), &had) || had.apart || !had.of.ends_with(".app") || real(target().path) != real(had.of)) return;
    scripts_.script_run(update_list_argv(had.of), folder_of(had.of), [this](int code, const std::string&, const std::string&) {
        KeptBlit k;  // (read again: an update may have kept another since)
        if (code != 0 || busy_ || !kept_read(small_file(keep_dir() + "/about"), &k)) return;
        k.apart = true;
        std::string bad;
        (void)fs_write(keep_dir() + "/about", kept_text(k), &bad);
    });
}

// The blit kept from before the last update put back, the one there kept
// in its place. The settings and blit's state are not touched, and nothing
// is fetched.
void UpdateFeature::go_back() {
    if (busy_) return status_.notify("An update is under way: go back once it is done");
    Back b;
    std::string why;
    if (!back_plan(&b, &why)) return status_.notify(why, 1);
    if (!status_.confirm("Go back to blit " + b.kept.version + " (from " + b.left + ")? It starts next time; your settings stay as they are.", "Go back")) return;
    busy_ = true;
    scripts_.script_run(back_argv(b), folder_of(b.where), [this, b](int code, const std::string& out, const std::string& err) {
        busy_ = false;
        if (code != 0) return status_.notify("Could not go back to blit " + b.kept.version + ": " + said(err, out), 2);
        status_.notify(back_done(b));
    });
}

// blit --go-back: the same with no window, for a blit that does not open one.
int UpdateFeature::go_back_here() {
    Back b;
    std::string why, out, err;
    if (!back_plan(&b, &why)) return std::fprintf(stderr, "blit: %s\n", why.c_str()), 1;
    ProcessSpec spec;
    spec.argv = back_argv(b);
    spec.err = Stdio::kPipe;
    if (process_run(std::move(spec), &out, 0, {}, {}, &err) != 0) return std::fprintf(stderr, "blit: could not go back to blit %s: %s\n", b.kept.version.c_str(), said(err, out).c_str()), 1;
    std::printf("%s\n", back_done(b).c_str());
    return 0;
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
