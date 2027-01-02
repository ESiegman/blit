#include "filepast.hpp"

#include <algorithm>
#include <ctime>
#include <unordered_set>

#include "linediff.hpp"

namespace blit {

std::string past_key(const PastText& t) {
    if (t.kind == PastText::kUndo) return "u" + std::to_string(t.state);
    return (t.kind == PastText::kDiscarded ? "d" : "v") + t.file;
}

std::vector<PastText> past_list(std::span<const Editor::UndoState> states, const std::unordered_map<u64, u64>& hashes, std::span<const HistoryEntry> versions, std::span<const DiscardedText> discarded) {
    std::vector<PastText> out;
    std::unordered_set<u64> kept;
    for (const HistoryEntry& e : versions) {
        PastText t;
        t.kind = e.saved ? PastText::kSaved : PastText::kTyped;
        t.when_ms = e.when_ms, t.hash = e.hash, t.file = e.file;
        kept.insert(e.hash);
        out.push_back(std::move(t));
    }
    for (const DiscardedText& d : discarded) {
        PastText t;
        t.kind = PastText::kDiscarded;
        t.when_ms = d.when * 1000, t.file = d.name;
        out.push_back(std::move(t));
    }
    // The first state is from before every step, at a time nobody kept.
    i64 first = 0;
    for (const Editor::UndoState& s : states)
        if (s.step && (!first || s.when_ms < first)) first = s.when_ms;
    for (const Editor::UndoState& s : states) {
        if (states.size() < 2) break;
        PastText t;
        const auto h = hashes.find(s.id);
        if (h != hashes.end()) {
            if (kept.contains(h->second)) continue;
            t.hash = h->second;
        }
        t.when_ms = s.step ? s.when_ms : first;
        t.state = s.id, t.step = s.step, t.now = s.current;
        out.push_back(std::move(t));
    }
    std::ranges::stable_sort(out, [](const PastText& a, const PastText& b) {
        if (a.when_ms != b.when_ms) return a.when_ms > b.when_ms;
        // (At one time: what was kept of a state is later than it, and a state's number grows.)
        const bool au = a.kind == PastText::kUndo, bu = b.kind == PastText::kUndo;
        if (au != bu) return bu;
        return au && (a.step == 0 || b.step == 0 ? a.step > b.step : a.state > b.state);
    });
    return out;
}

std::unordered_map<u64, u64> past_hashes(const Editor::UndoTexts& texts, u64 most) {
    std::unordered_map<u64, u64> out;
    u64 read = 0;
    texts.each([&](u64 id, std::span<const Piece> text) {
        u64 h = kFnvShortStart, size = 0;
        for (const Piece& p : text) size += p.len;
        if ((read += size) > most) return false;
        for (const Piece& p : text) h = history_hash(std::string_view(p.p, p.len), h);
        out[id] = h;
        return true;
    });
    return out;
}

void past_count(PastText* t, std::span<const u64> was, std::span<const u64> now) {
    t->added = t->removed = 0;
    for (const GitHunk& h : diff_lines(was, now)) t->added += h.count, t->removed += h.removed;
    t->counted = true;
}

std::string past_what(const PastText& t) {
    switch (t.kind) {
        case PastText::kSaved: return "saved";
        case PastText::kTyped: return "while typing";
        case PastText::kDiscarded: return "recovered, discarded";
        default: break;
    }
    // (The oldest steps are let go of past editor.undo_levels.)
    std::string out = t.step ? "undo step " + std::to_string(t.step) : t.state == 0 ? "as opened" : "as far back as undo goes";
    return t.now ? out + ", now" : out;
}

std::string past_clock(const PastText& t) {
    if (t.kind == PastText::kUndo && !t.step) return {};
    const std::time_t at = static_cast<std::time_t>(t.when_ms / 1000);
    std::tm tm{};
    localtime_r(&at, &tm);
    char b[40];
    std::strftime(b, sizeof b, " %b %H:%M:%S", &tm);
    char day[16];
    std::strftime(day, sizeof day, "%a ", &tm);
    return day + std::to_string(tm.tm_mday) + b;
}

std::string past_change(const PastText& t) {
    if (t.added == PastText::kUnread) return "cannot be read";
    if (t.added < 0) return {};
    if (!t.added && !t.removed) return "as now";
    return "+" + std::to_string(t.added) + " \xE2\x88\x92" + std::to_string(t.removed);
}

}  // namespace blit
