#include "linediff.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <string>

namespace blit {

std::vector<u64> line_hashes(std::string_view text) {
    const Piece whole{text.data(), static_cast<u32>(std::min<size_t>(text.size(), 0xFFFFFFFFu)), 0};
    return line_hashes(std::span<const Piece>(&whole, text.empty() ? 0 : 1));
}

std::vector<u64> line_hashes(std::span<const Piece> pieces) {
    std::vector<u64> out;
    std::string carry;  // the start of a line that crosses from one piece into the next
    bool open = false;  // a line has begun and not ended
    const std::hash<std::string_view> hash;
    for (const Piece& pc : pieces) {
        const char* p = pc.p;
        size_t n = pc.len;
        while (n > 0) {
            const char* nl = static_cast<const char*>(std::memchr(p, '\n', n));
            if (!nl) {
                carry.append(p, n);
                open = true;
                break;
            }
            const std::string_view rest(p, static_cast<size_t>(nl - p));
            if (open) {
                carry.append(rest);
                out.push_back(hash(carry));
                carry.clear();
                open = false;
            } else {
                out.push_back(hash(rest));
            }
            n -= rest.size() + 1;
            p = nl + 1;
        }
    }
    if (open) out.push_back(hash(carry));
    return out;
}

std::vector<GitHunk> diff_lines(std::span<const u64> base, std::span<const u64> now) {
    std::vector<GitHunk> out;
    // What the two have in common at either end is no part of the problem.
    size_t pre = 0;
    while (pre < base.size() && pre < now.size() && base[pre] == now[pre]) ++pre;
    size_t suf = 0;
    while (suf < base.size() - pre && suf < now.size() - pre && base[base.size() - 1 - suf] == now[now.size() - 1 - suf]) ++suf;
    const std::span<const u64> a = base.subspan(pre, base.size() - pre - suf), b = now.subspan(pre, now.size() - pre - suf);
    const int n = static_cast<int>(a.size()), m = static_cast<int>(b.size());
    // Lines [a0, a1) of the old text became lines [b0, b1) of the new.
    auto emit = [&](int a0, int a1, int b0, int b1) {
        if (a0 == a1 && b0 == b1) return;
        const u8 kind = a0 == a1 ? GitHunk::kAdded : b0 == b1 ? GitHunk::kDeleted : GitHunk::kModified;
        out.push_back({static_cast<u32>(pre) + static_cast<u32>(b0), static_cast<u32>(b1 - b0), kind, static_cast<u32>(a1 - a0)});
        out.back().old_line = static_cast<u32>(pre) + static_cast<u32>(a0);
    };
    if (n == 0 || m == 0) {
        emit(0, n, 0, m);
        return out;
    }

    // Myers: the furthest each diagonal k = x - y reaches with d edits, for
    // d = 0, 1, 2... until one reaches the end of both. What each round
    // started from is kept, to walk back along the path afterwards. That
    // is d numbers for round d, so the search gives up beyond a number of
    // edits past which the answer would be "nearly everything" anyway.
    constexpr int kMaxEdits = 1500;
    const int limit = std::min(n + m, kMaxEdits);
    std::vector<int> v(static_cast<size_t>(2 * limit + 3), 0);
    auto V = [&](int k) -> int& { return v[static_cast<size_t>(k + limit + 1)]; };
    std::vector<std::vector<int>> trace;
    int edits = -1;
    for (int d = 0; d <= limit && edits < 0; ++d) {
        trace.emplace_back(v.begin() + (limit + 1 - d), v.begin() + (limit + 1 + d) + 1);  // diagonals -d..d
        for (int k = -d; k <= d; k += 2) {
            int x = (k == -d || (k != d && V(k - 1) < V(k + 1))) ? V(k + 1) : V(k - 1) + 1;
            int y = x - k;
            while (x < n && y < m && a[static_cast<size_t>(x)] == b[static_cast<size_t>(y)]) ++x, ++y;
            V(k) = x;
            if (x >= n && y >= m) {
                edits = d;
                break;
            }
        }
    }
    if (edits < 0) {
        emit(0, n, 0, m);
        return out;
    }
    // Back along the path, noting each edit: where it was in both texts,
    // and whether it took a line of the old one or gave one of the new.
    struct Edit {
        int x, y;
        bool removed;
    };
    std::vector<Edit> path;
    int x = n, y = m;
    for (int d = edits; d > 0; --d) {
        const std::vector<int>& t = trace[static_cast<size_t>(d)];
        auto T = [&](int k) { return t[static_cast<size_t>(k + d)]; };
        const int k = x - y;
        const int from = (k == -d || (k != d && T(k - 1) < T(k + 1))) ? k + 1 : k - 1;
        const int px = T(from), py = px - from;
        path.push_back({px, py, from == k - 1});
        x = px;
        y = py;
    }
    std::reverse(path.begin(), path.end());
    // Edits with nothing unchanged between them are one run.
    int a0 = 0, a1 = 0, b0 = 0, b1 = 0;
    bool open = false;
    for (const Edit& e : path) {
        if (!open || e.x != a1 || e.y != b1) {
            if (open) emit(a0, a1, b0, b1);
            a0 = a1 = e.x;
            b0 = b1 = e.y;
            open = true;
        }
        if (e.removed) ++a1;
        else ++b1;
    }
    if (open) emit(a0, a1, b0, b1);
    return out;
}

i64 line_now(std::span<const GitHunk> changes, u64 line) {
    i64 shift = 0;
    for (const GitHunk& h : changes) {
        if (line < h.old_line) break;
        if (line < static_cast<u64>(h.old_line) + h.removed) return -1;
        shift += static_cast<i64>(h.count) - static_cast<i64>(h.removed);
    }
    return static_cast<i64>(line) + shift;
}

std::vector<LineMark> diff_marks(std::span<const u64> base, std::span<const u64> now) {
    std::vector<LineMark> out;
    size_t a = 0, b = 0;
    const auto same = [&](size_t to) {
        for (; b < to; ++a, ++b) out.push_back({'=', a, b});
    };
    for (const GitHunk& h : diff_lines(base, now)) {
        same(h.line);
        for (u32 k = 0; k < h.removed; ++k) out.push_back({'-', a++, b});
        for (u32 k = 0; k < h.count; ++k) out.push_back({'+', a, b++});
    }
    same(now.size());
    return out;
}

}  // namespace blit
