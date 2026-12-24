// Cards in notes (notecards.hpp): found in a text, named by an id that
// their history follows, their reviews read, and which card comes next.
#include "notecards.hpp"

#include <cstdio>
#include <string>

#include "notemd.hpp"
#include "notesdb.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
}

std::string said(std::string_view text) {
    std::string out;
    for (const NoteCard& c : note_cards(text)) {
        std::string one = std::to_string(c.line) + (c.id.empty() ? "" : "#" + c.id) + " " + c.question + " => " + c.answer + ";";
        for (size_t at = 0; (at = one.find('\n', at)) != std::string::npos;) one.replace(at, 1, "/");
        out += one;
    }
    return out;
}

void found() {
    check("a line each", said("# Parsing\n\nQ: What is a tree?\nA: Nodes.\n"), "2 What is a tree? => Nodes.;");
    check("one after the other", said("Q: a\nA: b\nQ: c\nA: d\n\nText.\n"), "0 a => b;2 c => d;");
    check("an empty line between", said("Q: a\n\nA: b\n\nmore\n"), "0 a => b;");
    check("several lines", said("Q: a\nand\nA: b\n- one\n- two\n\nmore\n"), "0 a/and => b/- one/- two;");
    check("math and code, empty lines in them", said("Q: a\n```cpp\nint x;\n\nint y;\n```\nA:\n$$\nx\ny\n$$\nso\n\nmore\n"), "0 a/```cpp/int x;//int y;/``` => $$/x/y/$$/so;");
    check("a block under an empty line", said("Q: a\nA: b\n\n$$\nx\n$$\n\n\n```c\ny\n```\nso\n\nmore\n\n```c\nz\n```\n"), "0 a => b//$$/x/$$//```c/y/```/so;");
    check("but not one after the list", said("- Q: a\n  A: b\n\n  ```\n  c\n  ```\n\n```\nd\n```\n"), "0 a => b//```/c/```;");
    check("in a list", said("- Q: a\n  b\n  ```\n    c\n  ```\n  A: d\n- next\n1. Q: e\n   A: f\n"), "0 a/b/```/  c/``` => d;7 e => f;");
    check("answers as items", said("- Q: a\n- A: b\n- Q: c\n- A: d\n"), "0 a => b;2 c => d;");
    check("windows' lines", said("Q: a\r\nA: b\r\n\r\nc\r\n"), "0 a => b;");
    check("a heading ends one", said("Q: a\n# H\nA: b\n\nQ: c\nA: d\n# I\n"), "4 c => d;");
    check("not finished", said("Q: a\n\ntext\n\nA: b\n\nQ:\nA: c\n\nQ: d\nA:\n\nQ: e\nQ: f\nA: g\n"), "13 f => g;");
    check("only text", said("---\nQ: a\nA: b\n---\n```\nQ: a\nA: b\n```\n<!--\nQ: a\nA: b\n-->\nFAQ: a\nA: b\n\nQ:a\nA:b\n"), "");
    check("a fence not closed, closed", said("Q: a\nA: b\n```cpp\nint x;\n"), "0 a => b/```cpp/int x;/```;");
    const std::vector<NoteCard> under = note_cards("# One\n\nQ: a\nA: b\n\n## Two\n\nQ: c\nA: d\n");
    check("their headings", under.size() == 2 ? under[0].heading + "," + under[1].heading : "", "One,Two");
}

// The text with its first card given an id.
std::string named(std::string text) {
    const std::vector<NoteCard> all = note_cards(text);
    if (all.empty()) return "none";
    return text.replace(all[0].id_from, all[0].id_to - all[0].id_from, note_card_id_put(text, all[0], "k3f9ab"));
}

void ids() {
    check("read at the end", said("Q: What? id:k3f9ab\nA: b\n"), "0#k3f9ab What? => b;");
    check("and at the start", said("Q: id:k3f9ab What?\nA: b\n"), "0#k3f9ab What? => b;");
    check("not in the middle", said("Q: What is id:x for?\nA: b\n"), "0 What is id:x for? => b;");
    check("put at the end", named("Q: What?  \nA: b\n"), "Q: What? id:k3f9ab  \nA: b\n");
    check("windows' lines", named("Q: What?\r\nA: b\r\n"), "Q: What? id:k3f9ab\r\nA: b\r\n");
    check("a new one in place of the old", named("Q: What? id:old\nA: b\n"), "Q: What? id:k3f9ab\nA: b\n");
    check("before a block", named("Q:\n```\nx\n```\nA: b\n"), "Q: id:k3f9ab\n```\nx\n```\nA: b\n");
    check("not into code that goes on", named("Q: say `one\ntwo` now\nA: b\n"), "Q: id:k3f9ab say `one\ntwo` now\nA: b\n");
    for (const char* text : {"Q: What?  \nA: b\n", "Q:\n```\nx\n```\nA: b\n", "Q: say `one\ntwo` now\nA: b\n", "  - Q: x\n    A: b\n"}) {
        const std::vector<NoteCard> a = note_cards(text), b = note_cards(named(text));
        check("the same card with it", b.size() == 1 ? b[0].id + b[0].question + b[0].answer : "", "k3f9ab" + (a.empty() ? "" : a[0].question + a[0].answer));
    }
    check("made up", note_card_id(0) + " " + note_card_id(1234567890123ull), note_card_id(0) + " " + note_card_id(1234567890123ull));
    check("one that can be read", said("Q: a id:" + note_card_id(987654321987ull) + "\nA: b\n"), "0#" + note_card_id(987654321987ull) + " a => b;");

    // Found again, wherever it has gone and whatever it says now.
    const auto where = [](const char* text, NoteCard was) {
        const std::optional<NoteCard> c = note_card_find(text, was);
        return c ? std::to_string(c->line) : "none";
    };
    NoteCard was;
    was.question = "a", was.answer = "b", was.id = "x1";
    check("by its id", where("Q: a\nA: b\n\nQ: new words id:x1\nA: new\n", was), "3");
    was.id.clear();
    check("by what it says", where("Q: c\nA: d\n\nQ: a\nA: b\n", was), "3");
    check("its answer changed", where("Q: c\nA: d\n\nQ: a\nA: other\n", was), "3");
    check("its question changed", where("Q: c\nA: d\n\nQ: other\nA: b\n", was), "3");
    check("the nearest of two", (was.line = 6, where("Q: a\nA: b\n\nQ: a\nA: b\n\nQ: c\nA: d\n", was)), "3");
    check("gone", where("Q: c\nA: d\n", was), "none");
}

void history() {
    CardReview r;
    (void)card_time_read("2026-12-24 09:15:03", &r.at);
    r.id = "k3f9ab", r.grade = CardGrade::kHard;
    const std::string line = card_review_line(r);
    check("a line", line, "2026-12-24 09:15:03 k3f9ab hard\n");
    const std::string log = "# comment\n2026-12-25 10:00:00 k3f9ab good\r\n<<<<<<< ours\n" + line + line + "2026-12-24 09:16:00 other fine\n2026-12-24 09:16:00 other easy\nhalf a li";
    std::string all;
    for (const CardReview& i : card_reviews(log)) all += card_review_line(i);
    check("two files put together: in order, each once", all, line + "2026-12-24 09:16:00 other easy\n2026-12-25 10:00:00 k3f9ab good\n");
    const CardHistory h = card_history(log);
    check("begun each day", std::to_string(h.new_on(r.at)) + std::to_string(h.new_on(r.at + kCardDay)), "20");
    CardHistory one;
    for (const CardReview& i : card_reviews(log)) one.add(i);
    check("the same as graded one by one", card_time_text(one.cards.find("k3f9ab")->second.state.due), card_time_text(h.cards.find("k3f9ab")->second.state.due));
    check("one taken back: the last of them", card_log_without("a\n" + line + "b\n" + line + "c\n", r).value_or("none"), "a\n" + line + "b\nc\n");
    check("none to take back", card_log_without("x" + line, r).value_or("none"), "none");
}

void next() {
    CardTime now = 0;
    (void)card_time_read("2026-12-24 09:00:00", &now);
    std::vector<NoteCardIn> cards;
    for (const char* id : {"n1", "n2", "later", "due", "over", "learn", "early", "n3"}) {
        NoteCardIn c;
        c.path = "A.md";
        c.card.id = id[0] == 'n' ? "" : id;
        c.card.question = id;
        cards.push_back(c);
    }
    CardHistory h;
    const auto put = [&](const char* id, CardState::Step step, CardTime due) {
        CardHistory::Of& o = h.cards[id];
        o.state.step = step, o.state.due = due, o.state.stability = 1, o.state.difficulty = 5, o.state.last = now - 10 * kCardDay, o.first = o.state.last;
    };
    put("later", CardState::kReview, now + 2 * kCardDay);
    put("due", CardState::kReview, now + 3600 * 5);  // (later today: today)
    put("over", CardState::kReview, now - 3 * kCardDay);
    put("learn", CardState::kLearning, now - 5);
    put("early", CardState::kRelearning, now + 300);
    const CardDay day = card_day(cards, h, now, 2);
    check("the day", std::to_string(day.due) + " " + std::to_string(day.fresh) + " " + std::to_string(day.waiting) + " " + card_time_text(day.next).substr(0, 10) + " " + std::to_string(day.then), "4 2 1 2026-12-26 1");
    std::string order;
    for (u32 begun = 0; begun < 10;) {
        const CardDay d = card_day(cards, h, now, 2);
        if (!d.card) break;
        order += cards[*d.card].card.question + " ";
        if (cards[*d.card].card.id.empty()) {
            cards[*d.card].card.id = "new" + std::to_string(++begun);
            put(cards[*d.card].card.id.c_str(), CardState::kReview, now + 9 * kCardDay);
            h.cards[cards[*d.card].card.id].first = now;
        } else {
            put(cards[*d.card].card.id.c_str(), CardState::kReview, now + 9 * kCardDay);
        }
    }
    check("being learned, overdue, due, new, then early", order, "learn over due n1 n2 early ");
    check("more asked for", card_day(cards, h, now, 3).card ? "one" : "none", "one");

    std::vector<NoteCardIn> twins(2);
    twins[0].card.id = twins[1].card.id = "x";
    note_cards_own(&twins);
    check("a copy has no history", twins[0].card.id + "," + twins[1].card.id, "x,");
}

void pages() {
    CardTime now = 0;
    (void)card_time_read("2026-12-24 09:00:00", &now);
    NoteCard c;
    c.question = "What is $x$?", c.answer = "A *name*.", c.heading = "a_b";
    CardPage p;
    p.note = "Algebra", p.card = &c, p.now = now, p.due = 3, p.fresh = 1;
    check("asked", card_page(p), "**Algebra** \xE2\x80\xBA a\\_b \xC2\xB7 3 due, 1 new\n\n---\n\nWhat is $x$?\n\n---\n\n`Space` shows the answer\n");
    p.shown = true;
    std::string page = card_page(p).substr(card_page(p).find("A *"));
    for (size_t at = 0; (at = page.find("\xC2\xA0")) != std::string::npos;) page.replace(at, 2, "_");
    check("answered", page, "A *name*.\n\n---\n\n`1`_Again,_1_min \xC2\xB7 `2`_Hard,_6_min \xC2\xB7 `3`_Good,_10_min \xC2\xB7 `4`_Easy,_8_days\n");
    CardDay day;
    day.next = now + kCardDay, day.then = 1, day.waiting = 2;
    check("done", card_page_done(day, 5, 12, now), "**Done for today**\n\n12 reviews. Next: 1 card tomorrow.\n\n2 new cards wait for another day. `n` goes on with them now.\n");
    check("none", card_page_done({}, 0, 0, now).substr(0, 16), "**No cards yet**");
}

}  // namespace

int main() {
    found();
    ids();
    history();
    next();
    pages();
    if (failures == 0) std::printf("notecards: ok\n");
    return failures != 0;
}
