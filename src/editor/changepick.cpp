#include "changepick.hpp"

#include <algorithm>
#include <span>
#include <utility>

#include "git.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::vector<std::string> lines_of(std::string_view text) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size() - 1);
        out.emplace_back(text.substr(at, nl + 1 - at));
        at = nl + 1;
    }
    return out;
}

std::vector<GitHunk> hunks_of(std::span<const std::string> a, std::span<const std::string> b) {
    auto hashes = [](std::span<const std::string> lines) {
        std::vector<u64> out;
        for (const std::string& l : lines) out.push_back(std::hash<std::string>{}(l));
        return out;
    };
    return diff_lines(hashes(a), hashes(b));
}

}  // namespace

PickFile pick_file(std::string path, const std::string* before, const std::string* after, PickHeading heading) {
    auto starts_part = [heading](std::string_view l, std::string* name) { return heading && heading(l, name); };
    PickFile f;
    f.path = std::move(path);
    f.there = before, f.stays = after;
    if (before) f.before = *before;
    if (after) f.after = *after;
    if (f.there == f.stays && f.before == f.after) return f;
    constexpr size_t kTextMost = 16u << 20;
    f.binary = std::max(f.before.size(), f.after.size()) > kTextMost || f.before.find('\0') != std::string::npos || f.after.find('\0') != std::string::npos;
    if (f.binary) {
        f.changes.emplace_back();
        return f;
    }
    const std::vector<std::string> a = lines_of(f.before), b = lines_of(f.after);
    // Each run of lines that differ, with the snapshot it is in; those of
    // one snapshot together, as one change.
    size_t was_from = 0;  // (the last change's end in a and in b)
    size_t now_from = 0;
    std::string section;
    size_t looked = 0;
    auto part = [](const std::vector<std::string>& of, size_t from, size_t to) { return std::vector<std::string>(of.begin() + static_cast<std::ptrdiff_t>(from), of.begin() + static_cast<std::ptrdiff_t>(to)); };
    const std::vector<GitHunk> hunks = hunks_of(a, b);
    for (size_t hi = 0; hi < hunks.size(); ++hi) {
        size_t b0 = hunks[hi].line, b1 = b0 + hunks[hi].count, a0 = was_from + (b0 - now_from), a1 = a0 + hunks[hi].removed;
        // (Lines added that start in the middle of a snapshot, as a diff may
        // have it: moved down to where the first one starts, if they can be.)
        std::vector<size_t> starts;
        std::string name;
        for (size_t i = b0; a0 == a1 && i < b1; ++i)
            if (starts_part(b[i], &name)) starts.push_back(i);
        if (!starts.empty() && starts[0] > b0) {
            const size_t k = starts[0] - b0, next = hi + 1 < hunks.size() ? hunks[hi + 1].line : b.size();
            if (b1 + k <= next && part(b, b0, b0 + k) == part(b, b1, b1 + k)) {
                b0 += k, b1 += k, a0 += k, a1 += k;
                starts.clear();
                for (size_t i = b0; i < b1; ++i)
                    if (starts_part(b[i], &name)) starts.push_back(i);
            }
        }
        for (; looked < a0; ++looked)
            if (starts_part(a[looked], &name)) section = name;
        std::string label = section;
        if (a0 < a1 && starts_part(a[a0], &name)) label = name;
        if (!f.changes.empty() && !label.empty() && starts.empty() && f.changes.back().label == label) {
            PickChange& c = f.changes.back();
            for (size_t i = was_from; i < a1; ++i) c.was.push_back(a[i]);
            for (size_t i = now_from; i < b1; ++i) c.now.push_back(b[i]);
        } else {
            // (Each snapshot that is added, a change of its own.)
            size_t from = b0;
            for (size_t i = 1; i < starts.size(); ++i) {
                starts_part(b[starts[i - 1]], &label);
                f.changes.push_back({static_cast<u32>(a0), {}, part(b, from, starts[i]), label, {}});
                from = starts[i];
            }
            if (!starts.empty()) starts_part(b[starts.back()], &label);
            f.changes.push_back({static_cast<u32>(a0), part(a, a0, a1), part(b, from, b1), label, {}});
        }
        was_from = a1, now_from = b1;
    }
    if (f.changes.empty()) f.changes.emplace_back();  // (an empty file, new or gone)
    return f;
}

std::string pick_text(const PickFile& f, bool* there, bool asked) {
    auto taken = [asked](const PickChange& c) { return c.state == PickChange::kAccepted || (asked && c.state == PickChange::kAsked); };
    const bool any = std::ranges::any_of(f.changes, taken);
    const bool all = std::ranges::all_of(f.changes, taken);
    *there = f.there ? f.stays || !all : any;
    if (!*there) return {};
    if (!any) return f.before;
    if (f.binary || (all && f.stays)) return f.after;
    const std::vector<std::string> a = lines_of(f.before);
    std::string out;
    size_t at = 0;
    for (const PickChange& c : f.changes) {
        for (; at < c.line && at < a.size(); ++at) out += a[at];
        for (const std::string& l : taken(c) ? c.now : c.was) out += l;
        at += c.was.size();
    }
    for (; at < a.size(); ++at) out += a[at];
    return out;
}

size_t pick_asked(const PickFile& f) {
    return static_cast<size_t>(std::ranges::count(f.changes, PickChange::kAsked, &PickChange::state));
}

std::string pick_diff(const PickFile& f, const std::string& name_before, const std::string& name_after) {
    const std::vector<std::string> a = lines_of(f.before);
    std::string body;
    size_t old_lines = 0, new_lines = 0;
    auto line = [&](char lead, const std::string& l) {
        body += lead;
        body += l;
        if (!l.ends_with('\n')) body += "\n\\ No newline at end of file\n";
        old_lines += lead != '+', new_lines += lead != '-';
    };
    size_t at = 0;
    for (const PickChange& c : f.changes) {
        for (; at < c.line && at < a.size(); ++at) line(' ', a[at]);
        for (const std::string& l : c.was) line('-', l);
        for (const std::string& l : c.now) line('+', l);
        at += c.was.size();
    }
    for (; at < a.size(); ++at) line(' ', a[at]);
    auto range = [](size_t n) { return std::string(n ? "1," : "0,") + std::to_string(n); };
    return "--- " + name_before + "\n+++ " + name_after + "\n@@ -" + range(old_lines) + " +" + range(new_lines) + " @@\n" + body;
}

PickPage pick_page(const std::vector<PickFile>& files, const PickWords& words, const std::function<std::string(const std::string&)>& shown) {
    constexpr size_t kLinesMost = 400;  // (of one change)
    PickPage p;
    auto starts_part = [&words](std::string_view l, std::string* name) { return words.heading && words.heading(l, name); };
    const std::string no = "  \xE2\x9C\x97 " + words.rejected;
    size_t row_at = 0;  // (where the line being put starts)
    auto put = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (p.style.empty() || p.style.back() != st) p.off.push_back(static_cast<u32>(p.text.size())), p.style.push_back(st);
        p.text += s;
    };
    auto end = [&](i32 file, i32 change, u32 line) {
        p.text += '\n';
        row_at = p.text.size();
        p.rows.push_back({file, change, line});
    };
    // (First on their line: one longer than the split is wide has them on show.)
    auto buttons = [&](i32 file, i32 change, const char* what) {
        for (const bool accept : {true, false}) {
            const u32 from = static_cast<u32>(p.text.size() - row_at);
            put("[" + (accept ? std::string("Accept") : words.reject) + what + "]", accept ? 1 : 2);
            p.buttons.push_back({static_cast<u32>(p.rows.size()), from, static_cast<u32>(p.text.size() - row_at), file, change, accept});
            put("  ", 0);
        }
    };
    size_t asked = 0, accepted = 0, rejected = 0, in = 0;
    for (const PickFile& f : files) {
        const size_t n = pick_asked(f);
        asked += n, in += n > 0;
        for (const PickChange& c : f.changes) accepted += c.state == PickChange::kAccepted, rejected += c.state == PickChange::kRejected;
    }
    auto count = [](size_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
    if (asked > 1) buttons(-1, -1, " all");
    put(asked ? count(asked, "change") + " to look over in " + count(in, words.file) : "Every change is looked over", 3);
    if (accepted || rejected) put("  \xC2\xB7 " + std::to_string(accepted) + " accepted, " + std::to_string(rejected) + " " + words.rejected, 4);
    end(-1, -1, ~0u);
    for (const std::string_view l : str_split(words.keys, '\n')) put(l, 4), end(-1, -1, ~0u);
    for (size_t fi = 0; fi < files.size(); ++fi) {
        const PickFile& f = files[fi];
        const i32 file = static_cast<i32>(fi);
        const size_t left = pick_asked(f);
        end(-1, -1, ~0u);
        if (left && f.changes.size() > 1) buttons(file, -1, "");
        put(shown(f.path), 3);
        if (!f.there) put("  " + words.fresh, 4);
        else if (!f.stays) put("  " + words.gone, 4);
        if (left && !f.note.empty()) put("  " + f.note, 4);
        if (left) {
            if (f.changes.size() > 1) put("  " + (left == f.changes.size() ? count(left, "change") : std::to_string(left) + " of " + count(f.changes.size(), "change") + " left"), 4);
        } else {
            const auto yes = static_cast<size_t>(std::ranges::count(f.changes, PickChange::kAccepted, &PickChange::state));
            put(yes == f.changes.size() ? "  \xE2\x9C\x93 accepted" : yes ? "  \xE2\x9C\x93 " + std::to_string(yes) + " accepted, " + std::to_string(f.changes.size() - yes) + " " + words.rejected : no, yes ? 1 : 2);
        }
        end(file, -1, ~0u);
        const std::vector<std::string> a = f.binary ? std::vector<std::string>{} : lines_of(f.before);
        for (size_t ci = 0; ci < f.changes.size(); ++ci) {
            const PickChange& c = f.changes[ci];
            const i32 change = static_cast<i32>(ci);
            const std::string name = !c.label.empty() ? c.label : f.binary ? "the file" : !f.there || !f.stays ? "the whole file" : "line " + std::to_string(c.line + 1);
            if (c.state != PickChange::kAsked) {
                put("  " + name, 4);
                put(c.state == PickChange::kAccepted ? "  \xE2\x9C\x93 accepted" : no, c.state == PickChange::kAccepted ? 1 : 2);
                end(file, change, c.line);
                continue;
            }
            put("  ", 0);
            buttons(file, change, "");
            put(name, 0);
            end(file, change, c.line);
            if (f.binary) {
                put(f.before.find('\0') == std::string::npos && f.after.find('\0') == std::string::npos ? "    too much to show: " : "    not text: ", 4);
                put(f.there ? count(f.before.size(), "byte") : "none", 2);
                put(" to ", 4);
                put(f.stays ? count(f.after.size(), "byte") : "none", 1);
                end(file, change, ~0u);
                continue;
            }
            size_t put_lines = 0, left_out = 0;
            auto line = [&](char lead, const std::string& l, u32 n) {
                if (put_lines++ >= kLinesMost) return void(++left_out);
                std::string number = lead == '+' ? std::string() : std::to_string(n + 1);
                put(std::string(number.size() < 6 ? 6 - number.size() : 0, ' ') + number + " ", 4);
                std::string_view s = l;
                const bool ends = s.ends_with('\n');
                if (ends) s.remove_suffix(1);
                put(std::string(1, lead) + " " + std::string(s), lead == '+' ? 1 : lead == '-' ? 2 : 0);
                if (!ends) put("  (no newline at the end)", 4);
                end(file, change, n);
            };
            // (Two lines around it; of a snapshot, no further than it goes.)
            std::string other;
            size_t from = std::min<size_t>(c.line, a.size());
            for (int n = 0; n < 2 && from > 0 && (c.label.empty() || !starts_part(a[from - 1], &other)); ++n) --from;
            for (size_t i = from; i < c.line && i < a.size(); ++i) line(' ', a[i], static_cast<u32>(i));
            size_t was = 0, now = 0;
            for (const GitHunk& h : hunks_of(c.was, c.now)) {
                for (; now < h.line; ++now, ++was) line(' ', c.was[was], c.line + static_cast<u32>(was));
                for (const size_t to = was + h.removed; was < to; ++was) line('-', c.was[was], c.line + static_cast<u32>(was));
                for (const size_t to = now + h.count; now < to; ++now) line('+', c.now[now], c.line + static_cast<u32>(was));
            }
            for (; was < c.was.size(); ++was) line(' ', c.was[was], c.line + static_cast<u32>(was));
            for (size_t i = c.line + c.was.size(), to = std::min(a.size(), i + 2); i < to && (c.label.empty() || (!a[i].starts_with("# ---") && !starts_part(a[i], &other))); ++i) line(' ', a[i], static_cast<u32>(i));
            if (left_out) {
                put("       " + std::to_string(left_out) + " more lines", 4);
                end(file, change, ~0u);
            }
        }
    }
    if (!p.text.empty()) p.text.pop_back();
    return p;
}

i64 pick_next(const std::vector<PickFile>& files, const std::vector<PickRow>& rows, size_t row) {
    i64 first = -1;
    for (size_t r = 0; r < rows.size(); ++r) {
        const PickRow& x = rows[r];
        if (x.change < 0 || files[static_cast<size_t>(x.file)].changes[static_cast<size_t>(x.change)].state != PickChange::kAsked) continue;
        if (r && rows[r - 1].file == x.file && rows[r - 1].change == x.change) continue;  // (its first row)
        if (first < 0) first = static_cast<i64>(r);
        if (r >= row) return static_cast<i64>(r);
    }
    return first;
}

i64 pick_step(const std::vector<PickRow>& rows, i64 row, bool on) {
    for (i64 to = row + (on ? 1 : -1); to > 0 && to < static_cast<i64>(rows.size()); to += on ? 1 : -1) {
        const PickRow &x = rows[static_cast<size_t>(to)], &before = rows[static_cast<size_t>(to - 1)];
        if (x.change >= 0 && (before.file != x.file || before.change != x.change)) return to;
    }
    return -1;
}

}  // namespace blit
