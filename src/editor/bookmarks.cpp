#include "bookmarks.hpp"

#include <algorithm>
#include <unordered_map>

namespace blit {

namespace {

constexpr size_t kAround = 3;    // (lines kept on each side)
constexpr size_t kTextMost = 200;  // (bytes of each)

std::string_view trimmed(std::string_view s) {
    constexpr std::string_view kBlank = " \t\r\n";
    const size_t a = s.find_first_not_of(kBlank);
    if (a == std::string_view::npos) return {};
    return s.substr(a, s.find_last_not_of(kBlank) - a + 1);
}

// Cut where a character starts, as an anchor's text is.
std::string_view cut(std::string_view s) {
    if (s.size() <= kTextMost) return s;
    size_t n = kTextMost;
    while (n > 0 && (static_cast<u8>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

std::string_view said(std::string_view line) { return cut(trimmed(line)); }

// Whether a line has enough in it to be told from others by its text alone.
bool telling(std::string_view s) {
    return std::ranges::count_if(s, [](char c) { return static_cast<u8>(c) >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }) >= 3;
}

// The lines' texts, one after another, apart by '\n' (an anchor's have none).
std::string joined(const std::vector<std::string>& lines) {
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) out += (i ? "\n" : "") + lines[i];
    return out;
}

std::vector<std::string> parted(const std::string& text, i64 count) {
    std::vector<std::string> out;
    size_t at = 0;
    for (i64 i = 0; i < count && at <= text.size(); ++i) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        out.push_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}

}  // namespace

std::vector<std::string_view> bookmark_split(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t at = 0;;) {
        const size_t nl = text.find('\n', at);
        out.push_back(text.substr(at, nl == std::string_view::npos ? nl : nl - at));
        if (nl == std::string_view::npos) return out;
        at = nl + 1;
    }
}

BookmarkLines bookmark_lines(const std::vector<std::string_view>& lines) {
    return {lines.size(), [&lines](u64 i) { return lines[static_cast<size_t>(i)]; }};
}

std::string bookmark_trim(std::string_view line) { return std::string(said(line)); }

BookmarkAnchor bookmark_anchor(const BookmarkLines& text, u64 line) {
    BookmarkAnchor a;
    if (line >= text.count) return a;
    a.text = said(text.line(line));
    for (u64 k = 1; k <= kAround && k <= line; ++k) a.before.emplace_back(said(text.line(line - k)));
    for (u64 k = 1; k <= kAround && line + k < text.count; ++k) a.after.emplace_back(said(text.line(line + k)));
    return a;
}

BookmarkFound bookmark_find(const BookmarkLines& text, const BookmarkAnchor& anchor, u64 was) {
    if (text.count == 0) return {};
    const u64 last = text.count - 1, near = std::min(was, last);
    // How many of its neighbours are around line i (a file's edge where one
    // was counts too), and whether those next to it are.
    auto around = [&](u64 i, bool* between) {
        int n = 0;
        bool next_to = true;
        for (u64 k = 1; k <= kAround; ++k) {
            const bool up = k <= anchor.before.size() ? k <= i && said(text.line(i - k)) == anchor.before[k - 1] : k > i;
            const bool down = k <= anchor.after.size() ? i + k <= last && said(text.line(i + k)) == anchor.after[k - 1] : i + k > last;
            n += up + down;
            if (k == 1) next_to = up && down;
        }
        if (between) *between = next_to;
        return n;
    };
    // The same text, by far the most often where it was.
    const auto same = [&](u64 i) { return said(text.line(i)) == anchor.text; };
    if (same(near) && around(near, nullptr) == 2 * static_cast<int>(kAround)) return {near, true};

    std::vector<u64> with;  // (the lines that say the same)
    for (u64 i = 0; i <= last; ++i)
        if (same(i)) with.push_back(i);
    auto far = [&](u64 i) { return i > near ? i - near : near - i; };
    // The text counts as much as three neighbours; the only line that says
    // it, if it says enough to be told by, more than all six.
    const int weight = with.size() == 1 && telling(anchor.text) ? 8 : 3;
    BookmarkFound best{near, false};
    int most = -1;
    for (const u64 i : with) {
        const int n = around(i, nullptr);
        if (n == 0 && !telling(anchor.text)) continue;
        if (weight + n > most || (weight + n == most && far(i) < far(best.line))) most = weight + n, best = {i, true};
    }
    // Or a line changed where it was, between the same two.
    for (u64 i = 0; i <= last; ++i) {
        if (same(i)) continue;
        bool between = false;
        const int n = around(i, &between);
        if (!between || (anchor.before.empty() && anchor.after.empty())) continue;
        if (n > most || (n == most && far(i) < far(best.line))) most = n, best = {i, true};
    }
    if (best.sure) return best;
    // Neither: where the most of its neighbours are, nearest to where it was.
    most = 0;
    for (u64 i = 0; i <= last; ++i) {
        const int n = around(i, nullptr);
        if (n > most || (n == most && n > 0 && far(i) < far(best.line))) most = n, best.line = i;
    }
    return best;
}

void bookmark_before(BookmarkPlace* p, u64 off, u64 remove_len, u64 line_start, u64 line_end, u64 text_at) {
    // (All that the line says, and the line break that makes it one: what is
    // left is no line of its own.)
    const u64 end = off + remove_len;
    p->going = remove_len > 0 && off <= text_at && end >= line_end && (off < line_start || end > line_end);
}

void bookmark_after(BookmarkPlace* p, u64 start, u64 old_end, u64 new_end, std::string_view put, u64 put_at, std::string_view text) {
    if (p->going || p->lost) {
        const bool going = p->going;
        p->going = false;
        // Put back, by the same edit or a later one: the line nearest to where it was.
        if (new_end > start && !text.empty()) {
            u64 at = 0, found = ~0ull, least = ~0ull;
            for (size_t i = 0; i <= put.size();) {
                const size_t nl = std::min(put.find('\n', i), put.size());
                const std::string_view l = put.substr(i, nl - i);
                if (said(l) == text) {
                    at = put_at + i + static_cast<u64>(l.find_first_not_of(" \t"));
                    const u64 far = at > p->at ? at - p->at : p->at - at;
                    if (far < least) least = far, found = at;
                }
                i = nl + 1;
            }
            if (found != ~0ull) {
                p->at = found;
                p->lost = false;
                return;
            }
        }
        if (going) {
            p->at = start;
            p->lost = true;
            return;
        }
    }
    if (p->at >= old_end) p->at = p->at - old_end + new_end;
    else if (p->at >= start) p->at = new_end;  // (part of its line taken out: what is left of it follows)
}

std::vector<BookmarkRow> bookmark_rows(const std::vector<Bookmark>& marks, const std::string& root, bool all) {
    auto inside = [&](const std::string& path) { return !root.empty() && path.size() > root.size() && path.starts_with(root) && path[root.size()] == '/'; };
    std::vector<size_t> order;
    for (size_t i = 0; i < marks.size(); ++i)
        if (all || inside(marks[i].path)) order.push_back(i);
    // (The project's files first, then the others; a file's by their lines.)
    std::ranges::stable_sort(order, [&](size_t a, size_t b) {
        const Bookmark &x = marks[a], &y = marks[b];
        const bool xi = inside(x.path), yi = inside(y.path);
        if (xi != yi) return xi;
        return x.path != y.path ? x.path < y.path : x.line != y.line ? x.line < y.line : x.id < y.id;
    });
    std::vector<BookmarkRow> out;
    size_t head = 0;
    for (const size_t i : order) {
        const std::string& path = marks[i].path;
        if (out.empty() || marks[out.back().mark].path != path) {
            head = out.size();
            out.push_back({true, inside(path) ? path.substr(root.size() + 1) : path, i, 0});
        }
        out.push_back({false, {}, i, 0});
        ++out[head].count;
    }
    return out;
}

std::vector<Bookmark> bookmarks_read(StateDb& db) {
    std::vector<Bookmark> out;
    (void)db.query("SELECT id, path, line, note, text, above, above_n, below, below_n, lost FROM bookmarks ORDER BY path, line, id", {}, [&](const StateRow& r) {
        Bookmark& b = out.emplace_back();
        b.id = r[0].integer();
        b.path = r[1].text();
        b.line = static_cast<u64>(std::max<i64>(0, r[2].integer()));
        b.note = r[3].text();
        b.anchor = {r[4].text(), parted(r[5].text(), r[6].integer()), parted(r[7].text(), r[8].integer())};
        b.lost = r[9].integer() != 0;
        return true;
    });
    return out;
}

bool bookmark_keep(StateDb& db, Bookmark* b, i64 now) {
    const std::vector<StateValue> row{b->path, b->line, b->note, b->anchor.text, joined(b->anchor.before), static_cast<u64>(b->anchor.before.size()),
                                      joined(b->anchor.after), static_cast<u64>(b->anchor.after.size()), b->lost ? 1 : 0};
    std::vector<StateValue> args = row;
    if (b->id > 0) {
        args.emplace_back(b->id);
        return db.exec("UPDATE bookmarks SET path=?, line=?, note=?, text=?, above=?, above_n=?, below=?, below_n=?, lost=? WHERE id=?", args);
    }
    args.emplace_back(now);
    if (!db.exec("INSERT INTO bookmarks(path, line, note, text, above, above_n, below, below_n, lost, made) VALUES(?,?,?,?,?,?,?,?,?,?)", args)) return false;
    b->id = db.last_id();
    return true;
}

bool bookmark_forget(StateDb& db, i64 id) { return db.exec("DELETE FROM bookmarks WHERE id=?", {id}); }

}  // namespace blit
