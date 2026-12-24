// The updater's part that knows no window (updatekeep.hpp): versions in
// semver's order, GitHub's answers read, a channel's newest, the versions
// skipped, the kept blit's note. The swaps themselves are run by
// tests/drive/update.py.
#include <cstdio>
#include <string>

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

    std::printf("%s\n", failed ? "failed" : "ok");
    return failed ? 1 : 0;
}
