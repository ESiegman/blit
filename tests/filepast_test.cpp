// A file's past as one list by time (filepast.hpp): its undo states, the
// versions kept of it and its discarded text, each told apart to the second
// and by its lines; and the text of every undo state read with the document
// left as it is (Editor::undo_texts), on random trees.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "filepast.hpp"
#include "linediff.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string whole(const Editor& ed) { return ed.buf.text(0, ed.buf.size()); }

static std::string joined(std::span<const Piece> text) {
    std::string out;
    for (const Piece& p : text) out.append(p.p, p.len);
    return out;
}

static std::string rows(const std::vector<PastText>& all) {
    std::string out;
    for (const PastText& t : all) out += (out.empty() ? "" : " | ") + past_what(t);
    return out;
}

static void one_list() {
    Editor ed;
    ed.open_bytes("a.txt", "one\n");
    for (const char* add : {"x", "y", "z"}) ed.begin_group(), ed.insert(add), ed.end_group();
    std::vector<Editor::UndoState> states = ed.undo_states();
    check("the states", std::to_string(states.size()), "4");
    for (Editor::UndoState& s : states)
        if (s.step) s.when_ms = 1'000'000 + s.step * 10'000;  // 1010, 1020, 1030 s
    const std::unordered_map<u64, u64> hashes = past_hashes(ed.undo_texts(), 1 << 20);
    check("each state's hash", std::to_string(hashes.size()), "4");

    // Saved after the second step (and the text before kept as it was), a
    // text discarded between the steps, a version from long before.
    const std::vector<HistoryEntry> versions{{1'021'500, true, history_hash("xyone\n"), "v2"}, {1'021'400, true, history_hash("one\n"), "v1"}, {5'000, false, history_hash("old\n"), "v0"}};
    const std::vector<DiscardedText> discarded{{"d1", "/w/a.txt", 1015, 4}};
    std::vector<PastText> all = past_list(states, hashes, versions, discarded);
    check("by time, a text that is a version only once", rows(all), "undo step 3, now | saved | saved | recovered, discarded | undo step 1 | while typing");
    check("not known to be the versions' texts: rows of their own", rows(past_list(states, {}, versions, {})), "undo step 3, now | saved | saved | undo step 2 | undo step 1 | as opened | while typing");
    check("a text never changed: its versions alone", rows(past_list(std::span(states).first(1), {}, versions, {})), "saved | saved | while typing");
    check("nothing at all", rows(past_list({}, {}, {}, {})), "");

    // Told apart: to the second, and by what has gone in and out since.
    std::map<std::string, int> keys, clocks;
    for (const PastText& t : all) ++keys[past_key(t)];
    check("each row its own key", std::to_string(keys.size()), "6");
    const std::vector<HistoryEntry> close{{1'003'000, true, 1, "c"}, {1'002'000, true, 2, "b"}, {1'001'000, true, 3, "a"}};
    for (const PastText& t : past_list({}, {}, close, {})) ++clocks[past_clock(t)];
    check("three saves in three seconds: three times", std::to_string(clocks.size()), "3");
    PastText t = all[1];
    check("not counted yet: nothing said", past_change(t), "");
    past_count(&t, line_hashes("a\nb\nc\n"), line_hashes("a\nB\nc\nd\n"));
    check("the lines gone in and out since", past_change(t), "+2 \xE2\x88\x92" "1");
    past_count(&t, line_hashes("a\n"), line_hashes("a\n"));
    check("the same", past_change(t), "as now");
    t.added = PastText::kUnread;
    check("one that is not there any more", past_change(t), "cannot be read");
    check("the first state's time is not known", past_clock(past_list(states, {}, {}, {}).back()), "");
    check("hashes only as far as asked", std::to_string(past_hashes(ed.undo_texts(), 14).size()), "2");
}

// Random edits, undos, redos, groups and trees gone about in: every state's
// text as it was when the document was in it.
static void every_state(u32 seed) {
    std::mt19937 rng(seed);
    auto pick = [&](u64 n) { return n ? rng() % n : 0; };
    Editor ed;
    ed.open_bytes("r.txt", "the first line\nthe second\nthe third\n");
    for (int i = 0; i < 300; ++i) {
        const u64 what = pick(10), size = ed.buf.size();
        if (what < 5) {
            const u64 at = pick(size + 1);
            const u64 end = std::min(size, at + pick(9));
            const std::string put(pick(7) + (at == end), static_cast<char>('a' + i % 26));
            ed.replace(at, end, put);
        } else if (what == 5) {
            ed.begin_group();
            for (int k = 0; k < 3; ++k) ed.replace(pick(ed.buf.size() + 1), 0, "<>");
            ed.end_group();
        } else if (what == 6) {
            ed.move_to(size, false);
            for (u64 k = 1 + pick(4); k-- > 0;) ed.backspace();  // (steps whose pieces are kept last to first)
        } else if (what < 9) {
            for (u64 k = 1 + pick(5); k-- > 0;) (void)ed.undo();
        } else if (pick(2)) {
            (void)ed.redo();
        } else {
            const std::vector<Editor::UndoState> all = ed.undo_states();
            (void)ed.undo_to(all[pick(all.size())].id);
        }
    }
    const std::string now = whole(ed);
    const u64 revision = ed.revision();
    std::map<u64, std::string> texts;
    ed.undo_texts().each([&](u64 id, std::span<const Piece> text) {
        if (!texts.emplace(id, joined(text)).second) check("each state once", std::to_string(id), "");
        return true;
    });
    const std::vector<Editor::UndoState> all = ed.undo_states();
    check("as many texts as states", std::to_string(texts.size()), std::to_string(all.size()));
    check("the document left as it was", whole(ed) + std::to_string(ed.revision()), now + std::to_string(revision));
    u64 current = 0;
    for (const Editor::UndoState& s : all)
        if (s.current) current = s.id;
    std::string one;
    check("one state's text by itself", ed.undo_text(current, &one) ? one : "none", now);
    check("no such state", ed.undo_text(~0ull, &one) ? "one" : "none", "none");
    for (const Editor::UndoState& s : all) {
        check("gone to", ed.undo_to(s.id) ? "yes" : "no", "yes");
        check(("seed " + std::to_string(seed) + ", state " + std::to_string(s.id)).c_str(), texts[s.id], whole(ed));
        if (failed > 5) return;
    }
}

int main() {
    one_list();
    for (u32 seed = 1; seed <= 60 && !failed; ++seed) every_state(seed);
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
