#include "lfs.hpp"

#include <cstdio>
#include <cstdlib>

#include "json.hpp"

namespace blit {

bool lfs_pointer(std::string_view head, LfsPointer* out) {
    if (!head.starts_with("version https://git-lfs.github.com/spec/v1\n") || head.size() > 1024) return false;
    LfsPointer p;
    for (size_t at = 0; at < head.size();) {
        size_t nl = head.find('\n', at);
        if (nl == std::string_view::npos) nl = head.size();
        const std::string_view l = head.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with("oid ")) p.oid = std::string(l.substr(4));
        else if (l.starts_with("size ")) p.size = std::strtoull(std::string(l.substr(5)).c_str(), nullptr, 10);
    }
    if (p.oid.empty()) return false;
    *out = std::move(p);
    return true;
}

bool lfs_pointer_here(const std::string& path, LfsPointer* out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[1025];
    const size_t n = std::fread(buf, 1, sizeof buf, f);
    std::fclose(f);
    return n <= 1024 && lfs_pointer(std::string_view(buf, n), out);
}

std::string lfs_include(std::string_view rel) {
    std::string out(rel);
    for (char& c : out)
        if (std::string_view("*[]{},\\!").contains(c)) c = '?';
    // (git-lfs takes the spaces off each pattern's ends)
    for (size_t i = 0; i < out.size() && out[i] == ' '; ++i) out[i] = '?';
    for (size_t i = out.size(); i > 0 && out[i - 1] == ' '; --i) out[i - 1] = '?';
    return out;
}

std::vector<LfsFile> lfs_ls_files(std::string_view out) {
    // "4d7a214614ab2935c943f9e0ff69d22eadbb8f32b1258daaa5e2ca24d17e2393 * data/big.bin"
    std::vector<LfsFile> files;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        const std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        const size_t sp = l.find(' ');
        if (sp == std::string_view::npos || sp + 3 > l.size() || (l[sp + 1] != '*' && l[sp + 1] != '-') || l[sp + 2] != ' ') continue;
        LfsFile f;
        f.oid = std::string(l.substr(0, sp));
        f.here = l[sp + 1] == '*';
        f.path = std::string(l.substr(sp + 3));
        while (!f.path.empty() && f.path.back() == '\r') f.path.pop_back();
        files.push_back(std::move(f));
    }
    return files;
}

std::vector<LfsLock> lfs_locks(std::string_view text) {
    std::vector<LfsLock> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value l : doc.root()) {
        LfsLock k;
        k.id = std::string(l["id"].str());
        k.path = std::string(l["path"].str());
        k.owner = std::string(l["owner"]["name"].str());
        k.locked_at = std::string(l["locked_at"].str());
        if (!k.path.empty()) out.push_back(std::move(k));
    }
    return out;
}

std::string lfs_size(u64 b) {
    char buf[32];
    const double d = static_cast<double>(b);
    if (b >= (1ull << 30)) std::snprintf(buf, sizeof buf, "%.2f GiB", d / (1ull << 30));
    else if (b >= (1ull << 20)) std::snprintf(buf, sizeof buf, "%.1f MiB", d / (1ull << 20));
    else if (b >= 1024) std::snprintf(buf, sizeof buf, "%.1f KiB", d / 1024);
    else std::snprintf(buf, sizeof buf, "%llu B", static_cast<unsigned long long>(b));
    return buf;
}

std::string lfs_markdown(const std::vector<LfsFile>& files, const std::vector<LfsLock>& locks, bool locks_read, const std::string& locks_why) {
    size_t missing = 0;
    for (const LfsFile& f : files) missing += !f.here;
    std::string md = "# Git LFS\n\n" + std::to_string(files.size()) + (files.size() == 1 ? " file" : " files") + " kept by LFS";
    md += missing ? ", " + std::to_string(missing) + " of them not fetched (only their pointers are here: \"Fetch the Git LFS files\" gets them).\n\n" : ", all fetched.\n\n";
    if (!files.empty()) {
        md += "| File | Here | Object |\n|---|---|---|\n";
        for (const LfsFile& f : files) md += "| `" + f.path + "` | " + (f.here ? "yes" : "**pointer only**") + " | `" + f.oid.substr(0, 12) + "` |\n";
        md += "\n";
    }
    md += "## Locks\n\n";
    if (!locks_read) md += "Not read: " + locks_why + "\n";
    else if (locks.empty()) md += "No file is locked.\n";
    else {
        md += "| File | Held by | Since | Lock |\n|---|---|---|---|\n";
        for (const LfsLock& k : locks) md += "| `" + k.path + "` | " + k.owner + " | " + k.locked_at + " | " + k.id + " |\n";
    }
    return md;
}

}  // namespace blit
