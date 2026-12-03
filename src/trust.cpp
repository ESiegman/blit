#include "trust.hpp"

#include <mutex>
#include <set>

#include "fsio.hpp"

namespace blit {

namespace {

std::mutex g_mu;

std::set<std::string> read_trusted() {
    std::set<std::string> out;
    std::string text;
    if (!fs_read(cache_dir() + "/trusted-folders", &text)) return out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        if (nl > at) out.emplace(text.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}

}  // namespace

bool folder_trusted(const std::string& root) {
    std::lock_guard l(g_mu);
    for (const std::string& t : read_trusted())
        if (root == t || root.starts_with(t + "/")) return true;
    return false;
}

void folder_trust(const std::string& root) {
    std::lock_guard l(g_mu);
    std::set<std::string> all = read_trusted();
    all.insert(root);
    std::string text, err;
    for (const std::string& t : all) text += t + "\n";
    fs_mkdirs(cache_dir(), &err);
    fs_write(cache_dir() + "/trusted-folders", text, &err);
}

}  // namespace blit
