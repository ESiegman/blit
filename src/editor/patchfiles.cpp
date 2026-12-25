// The files a patch changes (patchfiles.hpp).
#include "patchfiles.hpp"

namespace blit {

std::string patch_path(std::string_view s, bool strip) {
    std::string out;
    if (s.starts_with('"')) {
        for (size_t i = 1; i < s.size() && s[i] != '"'; ++i) {
            if (s[i] != '\\' || i + 1 >= s.size()) {
                out += s[i];
                continue;
            }
            const char c = s[++i];
            if (c >= '0' && c <= '7' && i + 2 < s.size()) {  // (\303\251: a byte in octal)
                out += static_cast<char>(((c - '0') << 6) | ((s[i + 1] - '0') << 3) | (s[i + 2] - '0'));
                i += 2;
            } else {
                out += c == 't' ? '\t' : c == 'n' ? '\n' : c;
            }
        }
    } else {
        out = std::string(s.substr(0, s.find('\t')));
        while (!out.empty() && (out.back() == '\r' || out.back() == ' ')) out.pop_back();
    }
    if (out == "/dev/null") return {};
    if (strip) {
        const size_t slash = out.find('/');
        out = slash == std::string::npos ? out : out.substr(slash + 1);
    }
    return out;
}

bool patch_hunk(std::string_view line, PatchHunk* h) {
    if (!line.starts_with("@@ -")) return false;
    // ("12,3": a line and how many; "12": one.)
    auto range = [&](size_t from, u64* at, u64* n) {
        u64* to = at;
        *at = 0, *n = 1;
        for (size_t i = from; i < line.size() && line[i] != ' '; ++i) {
            if (line[i] == ',') to = n, *n = 0;
            else if (line[i] >= '0' && line[i] <= '9' && *to < (u64{1} << 40)) *to = *to * 10 + static_cast<u64>(line[i] - '0');
        }
    };
    u64 old_at = 0;
    range(4, &old_at, &h->old_n);
    const size_t plus = line.find(" +", 4);
    if (plus == std::string_view::npos) h->new_at = h->new_n = 0;
    else range(plus + 2, &h->new_at, &h->new_n);
    return true;
}

std::vector<PatchFile> patch_files(std::string_view diff) {
    std::vector<PatchFile> out;
    bool open = false;  // (a file's headers being read: --- and +++ belong to it)
    bool in_git = false;
    bool copied = false;  // (made as a copy of another, which stays: "copy from", "copy to")
    size_t at = 0;
    while (at < diff.size()) {
        size_t end = diff.find('\n', at);
        if (end == std::string_view::npos) end = diff.size();
        std::string_view line = diff.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with("diff --git ")) {
            // (a/X b/Y: the names split where " b/" starts, for paths with spaces)
            std::string_view rest = line.substr(11);
            PatchFile f;
            if (rest.starts_with('"')) {
                const size_t close = rest.find("\" ", 1);
                f.from = patch_path(rest.substr(0, close == std::string_view::npos ? rest.size() : close + 1), true);
                f.to = close == std::string_view::npos ? f.from : patch_path(rest.substr(close + 2), true);
            } else {
                const size_t mid = rest.find(" b/");
                f.from = patch_path(rest.substr(0, mid), true);
                f.to = mid == std::string_view::npos ? f.from : patch_path(rest.substr(mid + 1), true);
            }
            out.push_back(std::move(f));
            open = in_git = true;
            copied = false;
            continue;
        }
        if (PatchHunk h; patch_hunk(line, &h)) {
            // (The hunk's lines skipped by its counts, "@@ -1,3 +1,4 @@": a
            // line taken out that began "-- " is not a file's header.)
            i64 old_n = static_cast<i64>(h.old_n), new_n = static_cast<i64>(h.new_n);
            while ((old_n > 0 || new_n > 0) && at < diff.size()) {
                size_t e = diff.find('\n', at);
                if (e == std::string_view::npos) e = diff.size();
                const char c = at < e ? diff[at] : ' ';
                at = e + 1;
                if (c == '-') --old_n;
                else if (c == '+') --new_n;
                else if (c != '\\') --old_n, --new_n;
            }
            open = false;
            continue;
        }
        if (line.starts_with("--- ")) {
            if (!open || !in_git) out.push_back({}), in_git = copied = false;  // (a plain diff's file starts here)
            if (!copied) out.back().from = patch_path(line.substr(4), true);
            open = true;
            continue;
        }
        if (open && !out.empty()) {
            PatchFile& f = out.back();
            if (line.starts_with("+++ ")) f.to = patch_path(line.substr(4), true);
            else if (line.starts_with("new file mode")) f.from.clear();
            else if (line.starts_with("deleted file mode")) f.to.clear();
            else if (line.starts_with("rename from ")) f.from = patch_path(line.substr(12), false);
            else if (line.starts_with("rename to ")) f.to = patch_path(line.substr(10), false);
            else if (line.starts_with("copy from ")) f.from.clear(), copied = true;
            else if (line.starts_with("copy to ")) f.to = patch_path(line.substr(8), false);
        }
    }
    return out;
}

}  // namespace blit
