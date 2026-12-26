// Which folders are trusted to run their own files, and which of their
// scripts (trust.hpp): a folder in a trusted one; a path with ".." in it as
// the folder it leads to, past links too; another machine's by its path;
// each script as it was approved, a new or changed one waiting alone; and
// what an older blit remembered.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

#include "fsio.hpp"
#include "scratch.hpp"
#include "trust.hpp"

using namespace blit;

static int failed = 0;

// (BLAKE2b-256 of "init.lua 3\nold" and "env -\n".)
static const std::string kOld = "39aa4d158f38fde8057dd18c1f5d59cc1a442df8336080c3f09c72510dd1b5e3";

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void put(const std::string& path, const std::string& text) {
    std::string err;
    (void)fs_mkdirs(parent_of(path), &err);
    if (!fs_write(path, text, &err)) std::printf("FAIL: cannot write %s: %s\n", path.c_str(), err.c_str()), ++failed;
}

static std::string yes(bool b) { return b ? "yes" : "no"; }

static std::string waiting(const std::string& dir) {
    std::string out;
    for (const std::string& f : folder_scripts_waiting(dir)) out += (out.empty() ? "" : " ") + f;
    return out;
}

int main() {
    std::string tmp = scratch_name("blit-trust-XXXXXX");
    if (!::mkdtemp(tmp.data())) return std::printf("FAIL: no folder\n"), 1;
    ::unsetenv("BLIT_TRUST_PROJECTS");
    ::setenv("BLIT_CACHE_DIR", (tmp + "/cache").c_str(), 1);
    trust_projects_set(true);
    const std::string a = tmp + "/a", b = tmp + "/b";
    put(a + "/sub/x", "x");
    put(b + "/x", "x");

    // ---- a folder, those in it, and paths that only begin with its name
    folder_trust(a);
    check("trusted", yes(folder_trusted(a)), "yes");
    check("one in it", yes(folder_trusted(a + "/sub")), "yes");
    check("one beside it", yes(folder_trusted(b)), "no");
    check("one beside it, by a path through it", yes(folder_trusted(a + "/../b")), "no");
    check("held back by that path", yes(folder_held_back(a + "/sub/../../b")), "yes");
    check("one in it, by a path out and back", yes(folder_trusted(b + "/../a/sub")), "yes");
    check("the folder above", yes(folder_trusted(a + "/..")), "no");
    check("with a slash at its end, and doubled", yes(folder_trusted(tmp + "//a/")), "yes");
    check("not there (no file system to ask)", yes(folder_trusted(a + "/gone/../../b/gone")), "no");
    put(b + "/deep/x", "x");
    std::error_code ec;
    std::filesystem::create_symlink(b + "/deep", a + "/link", ec);
    check("past a link, as the file system goes", trust_key(a + "/link/..") == trust_key(b + "/.") ? "b" : trust_key(a + "/link/.."), "b");
    folder_trust("ssh://box/home/me/p");
    check("another machine's", yes(folder_trusted("ssh://box/home/me/p/in")), "yes");
    check("another machine's, by a path through it", yes(folder_trusted("ssh://box/home/me/p/../q")), "no");
    folder_trust_later(a + "/../b");
    check("asked about: the same folder by either path", yes(folder_trust_asked(b)), "yes");

    // ---- its scripts
    check("no scripts: nothing waits", yes(folder_scripts_ok(a)), "yes");
    put(a + "/.blit/init.lua", "one");
    put(a + "/.blit/env", "export A=1");
    check("not approved: they wait", waiting(a), ".blit/env .blit/init.lua");
    folder_scripts_approve(a, folder_scripts(a));
    std::string env;
    check("approved", yes(folder_scripts_ok(a, &env)) + " " + env, "yes export A=1");
    put(a + "/.blit/local.lua", "mine");
    check("a local.lua since: it waits, the environment does not", waiting(a) + " " + yes(folder_scripts_ok(a, &env)) + " " + env, ".blit/local.lua no export A=1");
    const FolderScripts seen = folder_scripts(a);
    put(a + "/.blit/local.lua", "changed as the box was open");
    folder_scripts_approve(a, seen);
    check("approved as it was seen, not as it is now", waiting(a), ".blit/local.lua");
    folder_scripts_approve(a, {{".blit/local.lua", folder_scripts(a).at(".blit/local.lua")}});
    put(a + "/.blit/env", "export A=2");
    check("one approved once is known, one that never was is not", yes(folder_script_known(a, ".blit/env")) + yes(folder_script_known(a, ".blit/init.lua")) + yes(folder_script_known(a + "/sub", ".blit/env")), "yesyesno");
    check("a changed environment is not given out", waiting(a) + " " + yes(folder_scripts_ok(a, &env)) + " [" + env + "]", ".blit/env no []");
    folder_trust(a);
    check("trusted again for something else: it still waits", waiting(a), ".blit/env");
    put(a + "/.blit/init.lua", std::string((16u << 20) + 1, '-'));
    check("one too large to look at: never approved", waiting(a), ".blit/env .blit/init.lua");
    folder_scripts_approve(a, folder_scripts(a));
    check("nor by asking", waiting(a), ".blit/init.lua");
    put(b + "/.blit/init.lua", "b's");
    folder_scripts_approve(b, folder_scripts(b));
    check("a folder not trusted: nothing of it approved", waiting(b), ".blit/init.lua");

    // ---- as an older blit had it: one hash for init.lua and env
    const std::string c = tmp + "/c";
    put(c + "/.blit/init.lua", "old");
    put(tmp + "/cache/trusted-folders", c + "\t" + kOld + "\n" + a + "/../b\n");
    check("its hash still holds", waiting(c), "");
    std::string kept;
    (void)fs_read(tmp + "/cache/trusted-folders", &kept);
    check("and is kept anew", yes(kept.find("init.lua=") != std::string::npos), "yes");
    put(c + "/.blit/local.lua", "never looked at");
    check("a local.lua it did not look at waits", waiting(c), ".blit/local.lua");
    check("a folder kept with .. in it: the one it leads to", yes(folder_trusted(b)) + yes(folder_trusted(a)), "yesno");
    put(c + "/.blit/init.lua", "old, changed");
    put(tmp + "/cache/trusted-folders", c + "\t" + kOld + "\n");
    check("one that no longer holds: all wait", waiting(c), ".blit/init.lua .blit/local.lua");

    // ---- what a box can show whole
    std::string rows;
    for (int i = 0; i < 40; ++i) rows += (i ? "\n" : "") + std::string("break a.c:") + std::to_string(i);
    check("forty lines", yes(trust_box_shows(rows)), "yes");
    check("more", yes(trust_box_shows(rows + "\nshell true")), "no");
    check("blank ones count", yes(trust_box_shows(std::string(60, '\n') + "shell true")), "no");
    check("so does a long line, as it wraps", yes(trust_box_shows(std::string(3000, ' '))) + yes(trust_box_shows(std::string(5000, ' ') + "shell true")), "yesno");
    check("a Windows file's lines, tabs, and other alphabets", yes(trust_box_shows("break a\r\n\tprint \"\xC3\xA9\"\r\n")), "yes");
    check("what hides or turns text round is not shown", yes(trust_box_shows("a\rb")) + yes(trust_box_shows("a\x1b[8mb")) + yes(trust_box_shows("a\xE2\x80\xAE" "b")) + yes(trust_box_shows(std::string("a\0b", 3))) + yes(trust_box_shows("a\xff")), "nonononono");
    // ---- no longer trusted
    {
        auto listed = [](const std::vector<std::string>& v) {
            std::string s;
            for (const std::string& f : v) s += (s.empty() ? "" : " ") + f.substr(f.rfind('/') + 1);
            return s;
        };
        std::string why;
        const std::string up = tmp + "/up", in = up + "/in", deep = in + "/deep", beside = tmp + "/up2";
        put(in + "/.blit/init.lua", "x");
        put(deep + "/f", "");
        put(beside + "/f", "");
        for (const std::string& f : {up, deep, beside}) folder_trust(f);
        folder_scripts_approve(in, folder_scripts(in));
        check("what a folder is trusted by, and has trusted in it", listed(folder_trust_covers(in)), "up in deep");
        const bool done = folder_untrust(in, &why);
        check("no longer trusted: said to be done", yes(done) + why, "yes");
        check("the folder, the one it is in, the one in it; not one with a name like it", yes(folder_trusted(in)) + yes(folder_trusted(up)) + yes(folder_trusted(deep)) + yes(folder_trusted(beside)), "nononoyes");
        folder_trust(in);
        check("trusted again: its scripts wait to be shown", waiting(in), ".blit/init.lua");
        folder_trust("ssh://box/home/me/p");
        check("another machine's", yes(folder_untrust("ssh://box/home/me/p/", &why)), "yes");
        check("and it is not trusted then", yes(folder_trusted("ssh://box/home/me/p")), "no");
        check("one that was not trusted", listed(folder_trust_covers(a)), "");
    }

    trust_projects_set(false);
    check("trust.projects off: none waits", waiting(c) + yes(folder_scripts_ok(c)), "yes");
    std::filesystem::remove_all(tmp, ec);
    if (!failed) std::printf("trust: ok\n");
    return failed != 0;
}
