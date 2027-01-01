// The rows, the typed text and the preview of the list that every Git
// question for a commit, a branch or a tag asks with (revisions.hpp).
#include "revisions.hpp"

#include <algorithm>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr const char* kDot = "  \xC2\xB7 ";
constexpr size_t kMessageMost = 6;  // lines of a message shown: its files are to be seen under it
constexpr size_t kFilesMost = 300;

std::string commit_row(const GitCommit& c, const std::string& tail) {
    return c.hash + "  " + (c.subject.empty() ? std::string("(no description set)") : c.subject) + kDot + tail;
}

bool hash_like(std::string_view s) {
    bool digit = false;
    for (const char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
        digit |= c <= '9';
    }
    return digit && s.size() >= 7 && s.size() <= 64;  // (with no digit it may be a word: "defaced")
}

std::string_view take(std::string_view* s, char end) {
    const size_t at = std::min(s->find(end), s->size());
    const std::string_view out = s->substr(0, at);
    s->remove_prefix(std::min(at + 1, s->size()));
    return out;
}

}  // namespace

RevisionList revision_rows(const RevisionsKnown& known, const RevisionWants& wants, const std::vector<std::string>& used, size_t most) {
    RevisionList out;
    std::vector<Revision>& rows = out.rows;
    size_t listed = 0;
    const auto name = [&](const std::string& rev, const std::string& what, Revision::Kind kind) {
        const bool lately = std::ranges::find(used.begin(), used.begin() + static_cast<std::ptrdiff_t>(std::min(used.size(), kRevisionsUsed)), rev) !=
                            used.begin() + static_cast<std::ptrdiff_t>(std::min(used.size(), kRevisionsUsed));
        if (listed >= most && !lately) return out.left.push_back(rev);
        ++listed;
        rows.push_back({rev, rev + kDot + what, kind});
    };
    if (wants.branches && known.branches) {
        const auto takes = [&](const GitBranch& b) { return (wants.current || !b.current) && (wants.remotes || !b.remote); };
        const std::string first = wants.follows_first ? known.upstream : std::string();
        if (!first.empty() && std::ranges::any_of(*known.branches, [&](const GitBranch& b) { return b.name == first && takes(b); }))
            name(first, "the " + known.branch_said + " it follows", Revision::kBranch);
        for (const bool remote : {false, true})
            for (const GitBranch& b : *known.branches)
                if (b.remote == remote && b.name != first && takes(b)) name(b.name, (remote ? "remote " : "") + known.branch_said, Revision::kBranch);
    }
    listed = 0;
    if (wants.tags && known.tags)
        for (const std::string& t : *known.tags) name(t, "tag", Revision::kTag);
    if (wants.base) {
        const std::string base = wants.for_git ? "HEAD" : known.base;
        rows.push_back({base, base + kDot + known.base_said, Revision::kCommit});
    }
    if (wants.commits && known.log) {
        size_t n = 0;
        for (const GitCommit& c : *known.log) {
            if (wants.leave_out && wants.leave_out(c)) continue;
            rows.push_back({wants.changes || c.full.empty() ? c.hash : c.full, commit_row(c, wants.said ? wants.said(c, n) : c.author + ", " + c.when), Revision::kCommit});
            ++n;
        }
    }
    // The last used first, the rest as they were.
    size_t front = 0;
    for (size_t i = 0; i < used.size() && i < kRevisionsUsed; ++i) {
        const auto from = rows.begin() + static_cast<std::ptrdiff_t>(front);
        const auto at = std::find_if(from, rows.end(), [&](const Revision& r) { return r.rev == used[i]; });
        if (at == rows.end()) continue;
        std::rotate(from, at, at + 1);
        ++front;
    }
    return out;
}

std::string revision_read(std::string_view typed, std::string* why) {
    const std::string rev(str_trim(typed));
    if (!rev.starts_with('-')) return rev;
    if (why) *why = "\"" + rev + "\" is no revision";  // (git would take it as an option)
    return {};
}

bool revision_whole(std::string_view typed, const RevisionList& list, bool jj) {
    const std::string_view t = str_trim(typed);
    if (t.empty() || t.find(' ') != std::string_view::npos) return false;
    if (std::ranges::any_of(list.rows, [&](const Revision& r) { return r.rev == t; })) return false;
    if (std::ranges::find(list.left, t) != list.left.end()) return true;
    if (t == "HEAD" || t.ends_with("_HEAD")) return true;
    if (jj && (t == "@" || t.starts_with("@-") || t.starts_with("@+"))) return true;
    // (What no branch or tag can have in its name, after one.)
    if (t.find_first_of("~^") != std::string_view::npos && t[0] != '~' && t[0] != '^') return true;
    if (t.find("@{") != std::string_view::npos) return true;
    return hash_like(t) && std::ranges::none_of(list.rows, [&](const Revision& r) { return r.rev.starts_with(t) || r.row.starts_with(t); });
}

std::string revision_preview(std::string_view printed) {
    if (printed.find('\x1e') == std::string_view::npos) return {};
    std::string_view head = take(&printed, '\x1e');
    const std::string_view id = str_trim(take(&head, '\x1f')), author = take(&head, '\x1f'), when = take(&head, '\x1f'), refs = take(&head, '\x1f');
    std::string out;
    const std::string_view message = str_trim_right(head);
    size_t n = 0;
    if (message.empty()) out += "(no description set)\n";
    else
        for (const std::string_view line : str_lines(message))
            if (++n <= kMessageMost) out += std::string(line) + "\n";
    if (n > kMessageMost) out += "\xE2\x80\xA6 " + std::to_string(n - kMessageMost) + (n == kMessageMost + 1 ? " more line\n" : " more lines\n");
    std::string files;
    n = 0;
    while (!printed.empty()) {
        std::string_view line = take(&printed, '\n');
        if (str_trim(line).empty() || ++n > kFilesMost) continue;
        // (Git's "R100<tab>old<tab>new"; jj's "R {old => new}", as it is.)
        const char letter = line[0];
        if (const size_t tab = line.find('\t'); tab != std::string_view::npos) line.remove_prefix(tab + 1);
        else line.remove_prefix(std::min<size_t>(2, line.size()));
        files += std::string(1, letter) + "  ";
        if (const size_t tab = line.find('\t'); tab != std::string_view::npos) files += std::string(line.substr(0, tab)) + " \xE2\x86\x92 " + std::string(line.substr(tab + 1));
        else files += line;
        files += "\n";
    }
    // (How many files with who and when: on show in the few lines of a narrow window too.)
    out = std::string(id) + (refs.empty() ? std::string() : "  (" + std::string(refs) + ")") + "\n" + std::string(author) + ", " + std::string(when) + kDot +
          (n ? std::to_string(n) + (n == 1 ? " file" : " files") : std::string("no files changed")) + "\n\n" + out + (n ? "\n" : "") + files;
    if (n > kFilesMost) out += "\xE2\x80\xA6 " + std::to_string(n - kFilesMost) + " more\n";
    return out;
}

}  // namespace blit
