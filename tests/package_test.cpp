// The file that says which package a blit came in (package.hpp), as
// packaging/linux/package.sh and flatpak.sh write it.
#include <cstdio>
#include <string>

#include "package.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string read(const char* text) {
    const PackageInfo p = package_parse(text);
    return (p ? "[" + p.kind + "] " : std::string("none ")) + p.command;
}

int main() {
    check("a deb's", read("kind=deb\ncommand=blit\nremove=sudo apt remove blit\n"), "[deb] blit");
    check("Flatpak's", read("kind=Flatpak\ncommand=flatpak run io.github.esiegman.blit\nremove=flatpak uninstall io.github.esiegman.blit\n"),
          "[Flatpak] flatpak run io.github.esiegman.blit");
    check("no command named: blit", read("kind=rpm"), "[rpm] blit");
    check("CRLF, and a line not known", read("# made by hand\r\nkind=AUR\r\n\r\ncolour=red\r\n"), "[AUR] blit");
    check("no kind: not a package", read("command=blit\n"), "none blit");
    check("empty", read(""), "none blit");
    if (!failed) std::printf("package: ok\n");
    return failed ? 1 : 0;
}
