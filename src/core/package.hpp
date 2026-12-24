#pragma once
// The package this blit came in, if a package manager (apt, dnf, pacman,
// Flatpak) put it in place rather than the installer or a person: what
// packaging/linux wrote beside it, in share/blit/package. Such a blit
// leaves its updates and its removal to that package manager.
#include <string>
#include <string_view>

namespace blit {

struct PackageInfo {
    std::string kind;     // "deb", "rpm", "AUR", "Flatpak"; empty: not from a package
    std::string command;  // what starts it in a terminal ("blit", "flatpak run ...")
    explicit operator bool() const { return !kind.empty(); }
};

// The file's text: a key=value on each line (others, as remove=, the
// uninstaller's, left out).
PackageInfo package_parse(std::string_view text);

// This blit's own, read once (BLIT_PACKAGE_FILE: another file, the tests').
const PackageInfo& package_info();

}  // namespace blit
