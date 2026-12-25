// Where a repository is cloned from and to (gitclone.hpp): the address in
// what was typed, the folder it is given, what is shown of it, the command.
#include <cstdio>
#include <string>

#include "gitclone.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("spaces around it", clone_address("  https://example.invalid/a/b.git \n"), "https://example.invalid/a/b.git");
    check("a whole command", clone_address("$ git clone git@example.invalid:a/b.git"), "git@example.invalid:a/b.git");
    check("nothing", clone_address("  "), "");

    const struct {
        const char *address, *name;
    } names[] = {{"https://example.invalid/a/tool.git", "tool"},
                 {"https://example.invalid/a/tool/", "tool"},
                 {"git@example.invalid:a/tool.git", "tool"},
                 {"box:tool.git", "tool"},
                 {"ssh://git@example.invalid:2222/a/tool", "tool"},
                 {"/srv/git/tool/.git", "tool"},
                 {"../tool", "tool"},
                 {"/tmp/tool.bundle", "tool"},
                 {"https://example.invalid", ""},
                 {"https://example.invalid/", ""},
                 {"..", ""},
                 {"/", ""},
                 {"", ""}};
    for (const auto& n : names) check(std::string("the folder of ") + n.address, clone_name(n.address), n.name);

    check("a token is not shown", clone_shown("https://me:t0ken@example.invalid/a/b"), "https://example.invalid/a/b");
    check("an @ in the path is", clone_shown("https://example.invalid/a@b"), "https://example.invalid/a@b");
    check("ssh's short form is as it is", clone_shown("git@example.invalid:a/b"), "git@example.invalid:a/b");

    check("the command", clone_command("https://example.invalid/a/b.git", "/w/b"), "git clone -- https://example.invalid/a/b.git /w/b");
    check("quoted for sh", clone_command("a b;c", "/w/it's"), "git clone -- 'a b;c' '/w/it'\\''s'");
    check("an option is no option", clone_command("--upload-pack=x", "/w/x"), "git clone -- '--upload-pack=x' /w/x");
    check("of the home folder", clone_command("~/my repo", "/w/x"), "git clone -- \"$HOME\"/'my repo' /w/x");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("gitclone: ok\n");
    return failed ? 1 : 0;
}
