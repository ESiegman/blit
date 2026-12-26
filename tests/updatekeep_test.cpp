// The updater's part that knows no window (updatekeep.hpp): versions in
// semver's order, GitHub's answers read, a channel's newest, the versions
// skipped, the kept blit's note. The swaps themselves are run by
// tests/drive/update.py.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "process.hpp"
#include "scratch.hpp"
#include "updatekeep.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, bool ok) {
    if (!ok) std::printf("FAIL: %s\n", what), ++failed;
}

int main() {
    check("a patch is newer", version_newer("1.2.10", "1.2.9"));
    check("a release after its pre-release", version_newer("v1.0.0", "1.0.0-rc.1") && !version_newer("1.0.0-rc.1", "1.0.0"));
    check("pre-releases by number", version_newer("1.0.0-rc.10", "1.0.0-rc.2"));
    check("a build counts for nothing", !version_newer("1.0.0+5", "1.0.0"));
    check("a preview's version", version_preview("1.0.0-rc.1") && !version_preview("1.0.0") && !version_preview("1.0.0+linux-x86"));

    std::vector<Release> all;
    check("a list", releases_read(R"([{"tag_name":"agents-99aa","prerelease":true},{"tag_name":"v9.0.0","draft":true},
        {"tag_name":"v1.2.0","assets":[{"name":"a","browser_download_url":"u"}]},
        {"tag_name":"v1.3.0-rc.1"},{"tag_name":"v1.2.5","prerelease":true},{"tag_name":"v1.10.0-beta","prerelease":true}])", &all));
    check("versions alone, no drafts", all.size() == 4);
    check("its files", !all.empty() && all[0].files.size() == 1 && all[0].files[0].name == "a" && all[0].files[0].url == "u");
    const Release* s = release_newest(all, "stable");
    const Release* p = release_newest(all, "preview");
    check("stable: no pre-release, marked or by its version", s && s->version == "1.2.0");
    check("preview: the newest of all", p && p->version == "1.10.0-beta");
    check("one release, added", releases_read(R"({"tag_name":"v2.0.0"})", &all) && release_newest(all, "preview")->version == "2.0.0");
    check("not JSON", !releases_read("<html>", &all));
    check("none", !release_newest({}, "stable"));

    const std::string two = skips_with(skips_with("", "1.0.0"), "1.1.0");
    check("two skipped", two == "1.0.0\n1.1.0\n" && skips_have(two, "1.0.0") && !skips_have(two, "1.0"));
    check("skipped once", skips_with(two, "1.1.0") == two);
    check("no longer skipped", skips_without(two, "1.0.0") == "1.1.0\n");

    KeptBlit k;
    check("the note read back", kept_read(kept_text({"1.0.0", "/a b/x=y.app", "1.1.0"}), &k) && k.version == "1.0.0" && k.of == "/a b/x=y.app" && k.now == "1.1.0");
    check("half a note: none", !kept_read("version=1.0.0\n", &k) && !kept_read("", &k));

    check("a bundle", bundle_of("/Applications/blit.app/Contents/Resources/") == "/Applications/blit.app" && bundle_of("/A/my blit 2.app/Contents/MacOS/") == "/A/my blit 2.app");
    check("one in another's, or in a folder named like one: its own", bundle_of("/Users/x/old.app/blit.app/Contents/Resources/") == "/Users/x/old.app/blit.app" && bundle_of("/A/Host.app/Contents/Helpers/blit.app/Contents/Resources/") == "/A/Host.app/Contents/Helpers/blit.app");
    check("no bundle", bundle_of("/Users/x/dev.app/blit/build/").empty() && bundle_of("/usr/local/bin/").empty() && bundle_of("/x/.app/Contents/").empty() && bundle_of("").empty());
    {  // (another program's app where blit's was to be: left as it is)
        std::string name = scratch_name("blit-updatekeep-XXXXXX");
        if (::mkdtemp(name.data())) {
            const std::string app = name + "/other.app";
            const std::string kept = "mkdir -p '" + app + "/Contents/MacOS' && : >'" + app + "/Contents/MacOS/other'";
            check("an app made", std::system(kept.c_str()) == 0);
            ProcessSpec spec;
            spec.argv = update_install_argv(app, name + "/none.zip", "", {});
            spec.err = Stdio::kPipe;
            std::string out, err;
            check("not replaced, and why", process_run(std::move(spec), &out, 10000, {}, {}, &err) != 0 && err.find("not blit's own app") != std::string::npos && ::access((app + "/Contents/MacOS/other").c_str(), F_OK) == 0);
            std::filesystem::remove_all(name);
        }
    }

    std::printf("%s\n", failed ? "failed" : "ok");
    return failed ? 1 : 0;
}
