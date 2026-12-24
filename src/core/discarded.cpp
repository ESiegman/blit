#include "discarded.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <tuple>

#include "fsio.hpp"
#include "safewrite.hpp"

namespace blit {

namespace {

constexpr std::string_view kLead = "blit discarded\t";
constexpr size_t kHeadMost = 16 << 10;  // (a first line's bytes: a path is shorter)

// A file's first line ("blit discarded", when, the path); false: it is none.
bool head_read(std::string_view text, DiscardedText* out, size_t* length) {
    const size_t nl = text.substr(0, kHeadMost).find('\n');
    if (nl == std::string_view::npos || !text.starts_with(kLead)) return false;
    const std::string_view line = text.substr(kLead.size(), nl - kLead.size());
    const size_t tab = line.find('\t');
    if (tab == std::string_view::npos) return false;
    out->when = std::strtoll(std::string(line.substr(0, tab)).c_str(), nullptr, 10);
    out->path = line.substr(tab + 1);
    *length = nl + 1;
    return !out->path.empty();
}

// Every one there, the newest first, however old.
std::vector<DiscardedText> all_in(const std::string& folder) {
    std::vector<DiscardedText> out;
    DIR* d = ::opendir(folder.c_str());
    if (!d) return out;
    while (const dirent* e = ::readdir(d)) {
        if (e->d_name[0] == '.') continue;
        DiscardedText t;
        t.name = e->d_name;
        const int fd = ::open((folder + "/" + t.name).c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) continue;
        struct stat st{};
        std::string head(kHeadMost, '\0');
        ssize_t n = 0;
        if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) n = ::read(fd, head.data(), head.size());
        ::close(fd);
        size_t length = 0;
        if (n <= 0 || !head_read(std::string_view(head).substr(0, static_cast<size_t>(n)), &t, &length)) continue;
        t.size = static_cast<u64>(st.st_size) - length;
        out.push_back(std::move(t));
    }
    ::closedir(d);
    std::ranges::sort(out, [](const DiscardedText& a, const DiscardedText& b) { return std::tie(b.when, b.name) < std::tie(a.when, a.name); });
    return out;
}

bool too_old(const DiscardedText& t, i64 now) { return t.when < now - kDiscardedDays * 24 * 3600; }

}  // namespace

bool discarded_keep(const std::string& folder, const std::string& path, std::string_view text, i64 now, std::string* name, std::string* why, u64 most) {
    if (path.empty() || path.find('\n') != std::string::npos) return *why = "its name cannot be kept", false;
    if (!fs_mkdirs(folder, why)) return false;
    static u64 seq = 0;
    *name = std::to_string(now) + "-" + std::to_string(::getpid()) + "-" + std::to_string(++seq);
    SafeWrite w;
    if (w.begin(folder + "/" + *name, SafeWrite::kForce) != SafeWrite::kOpen || !w.add(std::string(kLead) + std::to_string(now) + "\t" + path + "\n") || !w.add(text) || !w.commit()) return *why = w.why(), false;
    u64 bytes = 0;
    for (const DiscardedText& t : all_in(folder)) {
        bytes += t.size;
        if (t.name != *name && (too_old(t, now) || bytes > most)) discarded_drop(folder, t.name);
    }
    return true;
}

std::vector<DiscardedText> discarded_list(const std::string& folder, i64 now) {
    std::vector<DiscardedText> out = all_in(folder);
    std::erase_if(out, [now](const DiscardedText& t) { return too_old(t, now); });
    return out;
}

bool discarded_read(const std::string& folder, const std::string& name, std::string* text, std::string* why) {
    if (!fs_read_whole(folder + "/" + name, text, why, (1ull << 30) + kHeadMost, {})) return false;
    DiscardedText t;
    size_t length = 0;
    if (!head_read(*text, &t, &length)) return *why = "it is not one of blit's", false;
    text->erase(0, length);
    return true;
}

void discarded_drop(const std::string& folder, const std::string& name) {
    if (!name.empty() && name.find('/') == std::string::npos) ::unlink((folder + "/" + name).c_str());
}

}  // namespace blit
