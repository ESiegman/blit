// What is kept of the lines on show (src/editor/linecache.hpp): which are
// asked about, in what runs; what moves with an edit; an answer that comes
// after the text has changed; and, over many edits at random, that no line
// said to hold has anything else than what its text says.
#include <cstdio>
#include <random>
#include <string>

#include "linecache.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

namespace {
struct Item {
    u32 col0 = 0, col1 = 0;
    bool line = false;
    std::string what;
    bool whole() const { return line; }
};
using Cache = LineCache<Item>;

// "2-5 9-10": what is asked about, run after run (each answered with nothing).
std::string runs(Cache c, std::vector<LineSpan> shown, u64 most = 100) {
    std::string out;
    for (LineSpan s; c.want(shown, most, &s);) {
        out += (out.empty() ? "" : " ") + std::to_string(s.first) + "-" + std::to_string(s.last);
        c.ask(s);
        c.answer({});
    }
    return out;
}
std::string has(Cache& c, u64 first, u64 last) {
    std::string out;
    for (u64 l = first; l < last; ++l)
        if (const std::vector<Item>* all = c.at(l))
            for (const Item& i : *all) out += (out.empty() ? "" : " ") + std::to_string(l) + ":" + i.what + (i.line ? "" : "@" + std::to_string(i.col0) + "-" + std::to_string(i.col1));
    return out;
}
// Lines 0 to 9 known: 3 has a sign and a word at 4 to 7, 5 a sign.
Cache made() {
    Cache c;
    c.ask({0, 10});
    c.answer({{3, {0, 0, true, "s"}}, {5, {0, 0, true, "t"}}, {3, {4, 7, false, "w"}}});
    return c;
}
}  // namespace

static void test_asking() {
    Cache c = made();
    check("what the answer has, by line", has(c, 0, 10), "3:s 3:w@4-7 5:t");
    check("lines known are not asked about", runs(c, {{0, 10}}), "");
    check("only the rest are", runs(c, {{6, 14}}), "10-14");
    check("on both sides", runs(Cache(c), {{0, 3}, {8, 12}, {20, 22}}), "10-12 20-22");
    check("a long run in parts", runs(c, {{0, 35}}, 10), "10-20 20-30 30-35");
    c.stale();
    check("all of them again, what they have kept", runs(c, {{2, 6}}) + " | " + has(c, 0, 10), "2-6 | 3:s 3:w@4-7 5:t");
    Cache d;
    d.ask({5, 8});
    check("one being asked about is on show, or not", std::to_string(d.asked_shown(std::vector<LineSpan>{{7, 9}})) + std::to_string(d.asked_shown(std::vector<LineSpan>{{8, 9}, {0, 5}})), "10");
    d.failed();
    check("one that failed is not asked at once again", runs(d, {{4, 9}}), "4-5 8-9");
    d.clear();
    d.ask({5, 8});
    d.dropped();
    check("one called off is", runs(d, {{4, 9}}), "4-9");
    Cache e;
    e.ask({0, 5000});
    e.answer({});
    e.trim({4000, 4050}, 1000);
    check("those far away are let go of", runs(e, {{3525, 4500}}) + " " + std::to_string(e.size()), " 1001");
}

static void test_edits() {
    const auto after = [](const LinesEdit& e) {
        Cache c = made();
        c.edited(e);
        return has(c, 0, 20) + " | " + runs(c, {{0, 9}});
    };
    check("typed before a word", after({3, 2, 3, 2, 3, 3}), "3:s 3:w@5-8 5:t | 3-4");
    check("inside it", after({3, 5, 3, 5, 3, 6}), "3:s 3:w@4-8 5:t | 3-4");
    check("after it", after({3, 9, 3, 9, 3, 10}), "3:s 3:w@4-7 5:t | 3-4");
    check("at the line's start", after({3, 0, 3, 0, 3, 1}), "3:s 3:w@5-8 5:t | 3-4");
    check("a line put in before it: it holds, moved", after({3, 0, 3, 0, 4, 0}), "4:s 4:w@4-7 6:t | 3-4");
    check("the line split before the word", after({3, 2, 3, 2, 4, 0}), "3:s 4:w@2-5 6:t | 3-5");
    check("the line taken out", after({3, 0, 4, 0, 3, 0}), "4:t | ");
    check("the line after joined to it", after({3, 9, 4, 0, 3, 9}), "3:s 3:w@4-7 4:t | 3-4");
    check("joined to the one before", after({2, 5, 3, 0, 2, 5}), "2:w@9-12 4:t | 2-3");
    check("the word taken out", after({3, 4, 3, 7, 3, 4}), "3:s 5:t | 3-4");
    check("lines 2 to 5 replaced by one", after({2, 0, 5, 0, 3, 0}), "3:t | 2-3 8-9");
}

static void test_late() {
    Cache c = made();
    c.stale();
    c.ask({3, 6});
    c.edited({4, 0, 4, 0, 5, 0});  // (a line put in while the answer is worked out)
    c.edited({3, 1, 3, 1, 3, 2});
    c.answer({{3, {0, 0, true, "new3"}}, {4, {0, 0, true, "new4"}}, {5, {0, 0, true, "new5"}}});
    check("an answer goes to its lines where they are now; one changed since is asked about again", has(c, 0, 10) + " | " + runs(c, {{3, 7}}), "3:s 3:w@5-8 5:new4 6:new5 | 3-5");
}

// A text of lines, a mark at every '#' of a line and one for the line if it
// has any: edits at random, answers now and then, late ones too.
static void test_random() {
    std::mt19937 rng(7);
    const auto pick = [&](size_t n) { return static_cast<size_t>(rng() % n); };
    std::vector<std::string> text(30, "a#b##c");
    const auto of = [&](u64 l) {
        std::vector<std::pair<u64, Item>> out;
        if (text[l].contains('#')) out.push_back({l, {0, 0, true, "s"}});
        for (u32 i = 0; i < text[l].size(); ++i)
            if (text[l][i] == '#') out.push_back({l, {i, i + 1, false, "h"}});
        return out;
    };
    Cache c;
    std::vector<std::pair<u64, Item>> pending;
    for (int round = 0; round < 20000 && !failed; ++round) {
        if (pick(4) == 0) {
            if (c.asking()) {
                c.answer(std::exchange(pending, {}));
            } else if (LineSpan s; c.want(std::vector<LineSpan>{{0, text.size()}}, 1 + pick(12), &s)) {
                c.ask(s);
                for (u64 l = s.first; l < s.last; ++l)
                    for (auto& x : of(l)) pending.push_back(x);
            }
        } else {
            LinesEdit e;
            e.row = pick(text.size());
            e.col = static_cast<u32>(pick(3) ? pick(text[e.row].size() + 1) : 0);
            e.old_row = std::min<u64>(text.size() - 1, e.row + (pick(3) ? 0 : pick(4)));
            e.old_col = static_cast<u32>(pick(3) ? pick(text[e.old_row].size() + 1) : 0);
            if (e.old_row == e.row) e.old_col = std::max(e.old_col, e.col);
            const char* const kPut[] = {"", "x", "#", "\n", "#\n", "ab\n#c", "\n\n"};
            const std::string put = text.size() > 60 ? "" : kPut[pick(std::size(kPut))];
            std::string joined = text[e.row].substr(0, e.col) + put;
            const std::string rest = text[e.old_row].substr(e.old_col);
            std::vector<std::string> made(1);
            for (const char ch : joined)
                if (ch == '\n') made.emplace_back();
                else made.back() += ch;
            e.new_row = e.row + made.size() - 1;
            e.new_col = static_cast<u32>(made.back().size());
            made.back() += rest;
            text.erase(text.begin() + static_cast<std::ptrdiff_t>(e.row), text.begin() + static_cast<std::ptrdiff_t>(e.old_row + 1));
            text.insert(text.begin() + static_cast<std::ptrdiff_t>(e.row), made.begin(), made.end());
            c.edited(e);
        }
        std::vector<bool> asked(text.size(), false);
        for (u64 l = 0; l < text.size(); ++l)
            if (LineSpan s; c.want(std::vector<LineSpan>{{l, l + 1}}, 1, &s)) asked[l] = true;
        for (u64 l = 0; l < text.size(); ++l) {
            if (asked[l]) continue;
            Cache want;
            want.ask({l, l + 1});
            want.answer(of(l));
            check("round " + std::to_string(round) + ", line " + std::to_string(l) + " \"" + text[l] + "\"", has(c, l, l + 1), has(want, l, l + 1));
        }
    }
}

int main() {
    test_asking();
    test_edits();
    test_late();
    test_random();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("linecache: all passed\n");
    return failed ? 1 : 0;
}
