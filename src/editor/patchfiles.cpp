// The files a patch changes (patchfiles.hpp).
#include "patchfiles.hpp"

namespace blit {

namespace {

// A path as the diff writes it: git's quotes ("a/x y\tz") taken off, what
// follows a tab (diff -u's time) left out, and its first folder dropped
// (-p1); "" for /dev/null.
std::string path_of(std::string_view s, bool strip) {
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

}  // namespace

std::vector<PatchFile> patch_files(std::string_view diff) {
    std::vector<PatchFile> out;
    bool open = false;  // (a file's headers being read: --- and +++ belong to it)
    bool in_git = false;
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
                f.from = path_of(rest.substr(0, close == std::string_view::npos ? rest.size() : close + 1), true);
                f.to = close == std::string_view::npos ? f.from : path_of(rest.substr(close + 2), true);
            } else {
                const size_t mid = rest.find(" b/");
                f.from = path_of(rest.substr(0, mid), true);
                f.to = mid == std::string_view::npos ? f.from : path_of(rest.substr(mid + 1), true);
            }
            out.push_back(std::move(f));
            open = in_git = true;
            continue;
        }
        if (line.starts_with("@@ -")) {
            // (The hunk's lines skipped by its counts, "@@ -1,3 +1,4 @@": a
            // line taken out that began "-- " is not a file's header.)
            auto count = [&](size_t from) -> long {
                const size_t comma = line.find(',', from), space = line.find(' ', from);
                if (comma == std::string_view::npos || comma > space) return 1;
                long n = 0;
                for (size_t i = comma + 1; i < line.size() && line[i] >= '0' && line[i] <= '9'; ++i) n = n * 10 + (line[i] - '0');
                return n;
            };
            long old_n = count(4);
            const size_t plus = line.find(" +", 4);
            long new_n = plus == std::string_view::npos ? 0 : count(plus + 2);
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
            if (!open || !in_git) out.push_back({}), in_git = false;  // (a plain diff's file starts here)
            out.back().from = path_of(line.substr(4), true);
            open = true;
            continue;
        }
        if (open && !out.empty()) {
            PatchFile& f = out.back();
            if (line.starts_with("+++ ")) f.to = path_of(line.substr(4), true);
            else if (line.starts_with("new file mode")) f.from.clear();
            else if (line.starts_with("deleted file mode")) f.to.clear();
            else if (line.starts_with("rename from ")) f.from = path_of(line.substr(12), false);
            else if (line.starts_with("rename to ")) f.to = path_of(line.substr(10), false);
        }
    }
    return out;
}

}  // namespace blit
