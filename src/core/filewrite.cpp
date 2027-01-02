// One file written for the user: looked at, written over as it was found, and
// kept to be undone (filewrite.hpp).
#include "filewrite.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <memory>
#include <random>
#include <system_error>
#include <utility>

#include "fnv.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kSum = " (sum ";
constexpr size_t kSumSize = kSum.size() + 8 + 1;  // (eight hex digits and the bracket)

// The line that says blit wrote it, near the text's start: where it begins,
// and where its words end (before what closes a comment). False: none.
bool mark_line(std::string_view text, size_t* from, size_t* end) {
    const std::string_view head = text.substr(0, 600);
    const size_t at = std::min(head.find("ritten by blit"), head.find("enerated by blit"));
    if (at == std::string_view::npos) return false;
    const size_t nl = text.rfind('\n', at);
    *from = nl == std::string_view::npos ? 0 : nl + 1;
    size_t to = std::min(text.find('\n', at), text.size());
    const auto trimmed = [&] {
        while (to > at && (text[to - 1] == ' ' || text[to - 1] == '\r' || text[to - 1] == '\t')) --to;
    };
    trimmed();
    for (const std::string_view close : {"*/", "-->"})
        if (text.substr(0, to).ends_with(close)) {
            to -= close.size();
            trimmed();
            break;
        }
    *end = to;
    return true;
}

// Where the sum is in it (npos: it has none).
size_t sum_at(std::string_view text) {
    size_t from = 0, end = 0;
    if (!mark_line(text, &from, &end) || end < from + kSumSize || text[end - 1] != ')') return std::string_view::npos;
    const size_t at = end - kSumSize;
    if (text.substr(at, kSum.size()) != kSum) return std::string_view::npos;
    const std::string_view hex = text.substr(at + kSum.size(), 8);
    return hex.find_first_not_of("0123456789abcdef") == std::string_view::npos ? at : std::string_view::npos;
}

std::string sum_of(std::string_view text) {
    u32 h = fnv1a32({});
    for (size_t at = 0; at < text.size();) {
        const size_t cr = std::min(text.find('\r', at), text.size());
        h = fnv1a32(text.substr(at, cr - at), h);
        at = cr + 1;
    }
    return std::format("{:08x}", h);
}

std::string beside(const std::string& path, std::string_view start) {
    std::random_device random;
    return std::format("{}/{}{:08x}-{}", parent_of(path), start, static_cast<u32>(random()), path_base(path));
}

bool is_link(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_symlink(path, ec);
}

void removed(const std::string& path) {
    std::string ignored;
    if (!path.empty() && fs_kind(path) == 1) (void)FileDisk().remove(path, &ignored);  // (blit's own copy beside it: nothing is lost with it)
}

}  // namespace

std::string file_unsealed(std::string_view text) {
    std::string out(text);
    if (const size_t at = sum_at(text); at != std::string_view::npos) out.erase(at, kSumSize);
    return out;
}

std::string file_sealed(std::string_view text) {
    std::string out = file_unsealed(text);
    size_t from = 0, end = 0;
    if (mark_line(out, &from, &end)) out.insert(end, std::string(kSum) + sum_of(out) + ")");
    return out;
}

FileOrigin file_seal_origin(std::string_view text) {
    size_t from = 0, end = 0;
    if (!mark_line(text, &from, &end)) return FileOrigin::kNotOurs;
    const size_t at = sum_at(text);
    if (at == std::string_view::npos) return FileOrigin::kUnknown;  // (written before there were sums, or the sum taken out)
    return text.substr(at + kSum.size(), 8) == sum_of(file_unsealed(text)) ? FileOrigin::kOurs : FileOrigin::kEdited;
}

std::string file_taken_question(const std::vector<std::string>& names, FileOrigin origin) {
    const bool one = names.size() == 1;
    constexpr size_t kShown = 5;
    std::string said;
    for (size_t i = 0; i < std::min(names.size(), kShown); ++i) said += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    if (names.size() > kShown) said += " and " + std::to_string(names.size() - kShown) + " more";
    const std::string it = one ? "it" : "them";
    said += one ? " is there already" : " are there already";
    switch (origin) {
        case FileOrigin::kOurs: said += ", as blit wrote " + it; break;
        case FileOrigin::kEdited: said += one ? ", and has changed since blit wrote it" : ", and not as blit wrote them"; break;
        case FileOrigin::kUnknown: said += ", and blit has no record of writing " + it; break;
        case FileOrigin::kNotOurs: said += one ? ", and blit did not write it" : ", and blit did not write all of them"; break;
    }
    return said + ". Write over " + it + "?";
}

bool FileWrite::look(std::string* why) {
    there = 0, size = 0, want = {FileWant::kNone, 0};
    if (is_remote(path)) {
        std::string at;
        const std::shared_ptr<Remote> r = remote_for(path, &at);
        RemoteStat st;
        if (!r || !r->stat(at, &st)) return *why = remote_error(path), false;
        there = std::min(st.kind, 2), size = st.size;
        if (there == 1) want = {FileWant::kVersion, st.modified_ns};
        return true;
    }
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        if (errno == ENOENT || errno == ENOTDIR) return true;
        return *why = std::strerror(errno), false;
    }
    there = S_ISREG(st.st_mode) ? 1 : 2, size = static_cast<u64>(st.st_size);
    if (there == 1) want = {FileWant::kVersion, file_stamp(path)};
    return true;
}

bool FileWrite::still(std::string* why) const {
    FileWrite now;
    now.path = path;
    if (!now.look(why)) return false;
    if (now.there == there && now.want.modified == want.modified) return true;
    return *why = !there ? "a file of that name is there now" : !now.there ? "it is no longer there" : "it has changed since you were asked", false;
}

bool FileWrite::hold(std::string* why) {
    before_.clear(), aside_.clear();
    if (there != 1) return true;
    if (size <= kWhole) return fs_read_whole(path, &before_, why, kWhole, {});
    aside_ = beside(path, ".blit-trash-");
    if (fs_copy(path, aside_, why, {})) return true;
    removed(std::exchange(aside_, {}));
    return false;
}

void FileWrite::held(bool ok) {
    tx = {what, 0, {}};
    std::string why, after;
    if (!ok) return removed(std::exchange(aside_, {}));
    if (aside_.empty() && fs_read_whole(path, &after, &why, kWhole, {})) {
        if (there != 1) tx.steps.push_back({FileStep::kMake, path, {}, {}, std::move(after)});
        else if (after != before_) tx.steps.push_back({FileStep::kText, path, {}, std::move(before_), std::move(after)});
        return;
    }
    // (Too large for its text to be kept: what was there goes to the Trash,
    // under a name of its own, and the new file there when it is undone.)
    if (there == 1 && aside_.empty()) {
        aside_ = beside(path, ".blit-trash-");
        if (!fs_write(aside_, before_, &why)) return;
    }
    if (there == 1) tx.steps.push_back({FileStep::kMove, path, aside_, {}, {}});
    tx.steps.push_back({FileStep::kCopy, part(), path, {}, {}});
    // (No Trash to put it in: it stays beside the file, and is put back from there.)
    if (std::string into; there == 1 && trash && trash(aside_, &into, &why)) tx.steps.push_back({FileStep::kTrash, aside_, std::move(into), {}, {}});
}

bool FileWrite::put(std::string bytes, std::string* why) {
    if (const std::string dir = parent_of(path); !dir.empty() && fs_kind(dir) == 0 && !fs_mkdirs(dir, why)) return false;
    if (!hold(why)) return false;
    bool ok = false;
    if (is_remote(path)) {
        std::string at;
        i64 when = 0;
        const std::shared_ptr<Remote> r = remote_for(path, &at);
        if (!r) *why = remote_error(path);
        else ok = r->write_over(at, std::move(bytes), want, false, why, &when) == SafeWrite::kOpen;
    } else {
        SafeWrite out;
        const int how = out.begin(path, 0, want);
        ok = how == SafeWrite::kOpen && out.add(bytes) && out.commit();
        if (!ok) *why = how == SafeWrite::kReadOnly ? "it is read-only" : out.why();
    }
    if (!ok && why->empty()) *why = "it could not be written";
    held(ok);
    return ok;
}

const std::string& FileWrite::part() {
    if (part_.empty()) part_ = beside(path, ".blit-part-");
    return part_;
}

void FileWrite::drop_part() { removed(part_); }

bool FileWrite::put_part(std::string* why) {
    bool ok = still(why) && (!there || FileDisk().writable(path, why)) && hold(why);
    if (ok) {
        if (!is_remote(path) && !is_link(path)) {
            ok = std::rename(part().c_str(), path.c_str()) == 0;
            if (!ok) *why = std::strerror(errno);
        } else {
            ok = fs_copy(part(), path, why, {});
        }
        held(ok);
    }
    drop_part();
    return ok;
}

}  // namespace blit
