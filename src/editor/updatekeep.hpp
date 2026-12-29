#pragma once
// What the updater (src/app/appupdate.cpp) knows without a window: which of
// two versions is newer, the releases GitHub lists and the newest of a
// channel, the versions skipped, and the blit kept from before the last
// update (what it is of, how it is kept and put back: a few lines of sh).
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// Whether version a comes after `than`, as semver orders them: "1.2.3"
// (a "v" in front, and a "+build" after, left out) by its numbers; then a
// pre-release ("-rc.1") before the release, and two of them by their
// dot-separated words in turn (numbers as numbers and before any other
// word, which go in ASCII order; fewer words first, the rest the same).
bool version_newer(std::string_view a, std::string_view than);
// Whether it is a pre-release's ("1.2.0-rc.1").
bool version_preview(std::string_view v);

struct ReleaseFile {
    std::string name, url;
};
struct Release {
    std::string version;   // (its tag, without the "v")
    bool preview = false;  // marked a pre-release on GitHub, or its version a pre-release's
    std::vector<ReleaseFile> files;
};
// The releases of GitHub's answer, one or a list of them, added to *out: drafts
// left out, and what is not a version of blit (the agents' releases are in
// the same list). False: it is not JSON.
bool releases_read(std::string_view json, std::vector<Release>* out);
// The newest of a channel: "stable" the full releases alone, "preview"
// every one. Null: none.
const Release* release_newest(const std::vector<Release>& all, std::string_view channel);

// The versions skipped, a line each, in the file's text.
bool skips_have(std::string_view text, std::string_view version);
std::string skips_with(std::string_view text, std::string_view version);
std::string skips_without(std::string_view text, std::string_view version);

// The blit an update replaced, kept as DIR/copy (blit.app's folder, the
// installer's, or the AppImage) with DIR/about, which says this.
struct KeptBlit {
    std::string version;  // its own
    std::string of;       // where it was
    std::string now;      // the version put there in its place
    bool apart = true;    // no copy of it was ever beside blit.app under an app's name (false: kept by blit 1.0.0, see update_list_argv)
};
bool kept_read(std::string_view about, KeptBlit* out);  // (false: not one)
std::string kept_text(const KeptBlit& k);

// The bundle a program with this base folder (SDL_GetBasePath's:
// X.app/Contents/Resources/) is in: the innermost, as a folder further up
// may be another program's app, or only named like one. Empty: none.
std::string bundle_of(std::string_view base);

// The programs that put the one in place of the other:
//
// `file` (a release's, checked) at `where`, what was there kept in
// `keep_dir` as `kept` says ("": not kept). Prints "not kept" when all
// went well but that.
// On a Mac no copy on the way has a name that ends in .app, but for the one
// unpacked in $TMPDIR: Spotlight and LaunchServices take any such folder in
// /Applications for an app, a hidden one too, and list blit twice.
std::vector<std::string> update_install_argv(const std::string& where, const std::string& file, const std::string& keep_dir, const KeptBlit& kept);
// The one kept in `keep_dir` back at `where`, and what was there kept in
// its place, as `kept` says. Asks no network.
std::vector<std::string> update_back_argv(const std::string& where, const std::string& keep_dir, const KeptBlit& kept);
// The blit.app at `where` listed again with LaunchServices, which then lets
// go of the kept copy it still takes for an app: blit 1.0.0 had it beside
// blit.app as .blit-old.app, and the listing follows the folder it is of.
std::vector<std::string> update_list_argv(const std::string& where);

}  // namespace blit
