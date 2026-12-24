#include "package.hpp"

#include <algorithm>
#include <cstdlib>

#include "fsio.hpp"
#include "remote.hpp"

namespace blit {

PackageInfo package_parse(std::string_view text) {
    PackageInfo out;
    while (!text.empty()) {
        const size_t nl = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(std::min(nl + 1, text.size()));
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.starts_with("kind=")) out.kind = line.substr(5);
        else if (line.starts_with("command=")) out.command = line.substr(8);
    }
    if (out.command.empty()) out.command = "blit";
    return out;
}

const PackageInfo& package_info() {
    static const PackageInfo info = [] {
        std::string path;
        if (const char* own = std::getenv("BLIT_PACKAGE_FILE"); own && *own) {
            path = own;
        } else {
            path = program_path();
            const size_t slash = path.rfind('/');
            if (slash == std::string::npos) return PackageInfo{};
            path.resize(slash);
            path += "/../share/blit/package";
        }
        std::string text, why;
        if (!fs_read_whole(path, &text, &why, 1 << 12, {})) return PackageInfo{};
        return package_parse(text);
    }();
    return info;
}

}  // namespace blit
