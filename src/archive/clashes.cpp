// Before an archive is taken out to a folder (archive.hpp): a folder's name
// that is free, the files that are there already, and what to ask of them.
// Apart from archive.cpp, whose readers need no other machine.
#include <map>

#include "archive.hpp"
#include "fsio.hpp"
#include "remote.hpp"

namespace blit {

std::string archive_folder_free(const std::string& folder) {
    std::string out = folder;
    for (int n = 2; fs_kind(out) != 0 && n < 1000; ++n) out = folder + " " + std::to_string(n);
    return out;
}

// (Another machine's folders are listed, each once: asked of file by file,
// each would be an answer to wait for.)
std::vector<std::string> archive_clashes(const Archive& a, std::string_view under, const std::string& dir) {
    std::vector<std::string> out;
    std::map<std::string, std::map<std::string, bool>> listed;  // (what is in a folder, and whether each is a folder)
    auto in = [&](const std::string& folder) -> const std::map<std::string, bool>& {
        const auto [it, fresh] = listed.try_emplace(folder);
        if (fresh)
            for (const FsEntry& e : fs_list(folder)) it->second[e.name] = e.dir;
        return it->second;
    };
    const bool far = is_remote(dir);
    for (const auto& [e, rel] : archive_part(a, under)) {
        if (e->dir) continue;
        bool there = !far && fs_kind(dir + "/" + rel) == 1;
        if (far) {
            std::string folder = dir;
            for (size_t at = 0;;) {
                const size_t slash = rel.find('/', at);
                const std::string name = rel.substr(at, slash == std::string::npos ? slash : slash - at);
                const auto& names = in(folder);
                const auto it = names.find(name);
                if (it == names.end()) break;
                if (slash == std::string::npos) there = !it->second;
                if (slash == std::string::npos || !it->second) break;
                folder += "/" + name, at = slash + 1;
            }
        }
        if (there) out.push_back(rel);
    }
    return out;
}

ArchiveAsk archive_ask(const std::vector<std::string>& there, const std::string& dir) {
    const bool one = there.size() == 1;
    std::string names;
    for (size_t i = 0; i < there.size() && i < 3; ++i) names += (i ? ", " : "") + there[i];
    if (there.size() > 3) names += " and " + std::to_string(there.size() - 3) + " more";
    return {names + (one ? " is" : " are") + " in " + dir + " already", one ? "Keep it, extract the rest" : "Keep those, extract the rest", one ? "Replace it" : "Replace them"};
}

}  // namespace blit
