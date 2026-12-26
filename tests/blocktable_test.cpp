// A table fetched a block of rows at a time (src/editor/blocktable.hpp), its
// rows played: what is asked for and when, what is kept, an order made while
// a block is on its way, an answer of no rows where there are some, and a
// table that cannot be read any more.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "blocktable.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

struct Played final : BlockTable {
    Played(u64 rows, std::function<void()> drawn) : BlockTable(std::move(drawn)) { begin({{"n"}, {"twice"}}, rows, {}); }
    ~Played() override { end(); }
    std::string kind() const override { return "played"; }
    std::string lost() const override { return gone ? "gone" : ""; }

    bool ask_rows(u64 start, u64 count, Block* out, const std::function<bool()>& some, const std::stop_token& stop) const override {
        std::unique_lock lock(mu);
        asked += std::to_string(start) + " ";
        cv.wait(lock, stop, [&] { return !held; });
        some_there = some();
        if (gone) return false;
        if (none) return true;
        for (u64 r = start; r < std::min(start + count, there); ++r) {
            out->numbers.push_back(order + r);
            out->rows.push_back({std::to_string(order + r)});  // (its second cell left out: empty)
        }
        return !stop.stop_requested();
    }
    bool ask_order(const std::vector<TableFilter>&, const TableSort& sort, i64, i64* kept, u64* rows, std::string* why, const std::stop_token&) override {
        if (sort.empty()) return *why = "no such column", false;
        std::lock_guard lock(mu);
        order = 1000, there = 300;
        *kept = 5, *rows = there;
        return true;
    }
    void hold(bool on) {
        {
            std::lock_guard lock(mu);
            held = on;
        }
        cv.notify_all();
    }
    std::string took() {
        std::lock_guard lock(mu);
        return std::exchange(asked, {});
    }
    // Once nothing is on its way.
    void settle() {
        for (int i = 0; i < 2000 && fetching(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    mutable std::mutex mu;
    mutable std::condition_variable_any cv;
    mutable std::string asked;
    mutable bool some_there = false;
    std::atomic<bool> gone{false}, none{false};
    bool held = false;
    u64 order = 0, there = 100'000;
};

}  // namespace

int main() {
    std::atomic<int> told{0};
    Played t(100'000, [&] { ++told; });
    std::vector<std::string> row;
    const std::string first = t.took();
    check("its first block is here", first + (t.here(255) ? "here" : "not") + (t.here(256) ? "" : " only"), "0 here only");
    t.row(3, row);
    check("a row, as wide as the columns", row.size() == 2 ? row[0] + "|" + row[1] : "?", "3|");

    t.hold(true);
    const std::string blank = t.cell(600, 0);
    check("one not here is empty, at once", blank + (t.fetching() ? "asked" : ""), "asked");
    for (const u64 r : {5000, 5001, 9000, 600}) (void)t.cell(r, 0);
    t.hold(false);
    t.settle();
    const std::string asked = t.took();
    check("each block asked for once", std::to_string(std::ranges::count(asked, ' ')) + (asked.ends_with("4864 ") || asked.ends_with("512 ") ? " the latest first" : ""), "3 the latest first");
    check("and drawn again as each came", std::to_string(told.load()), "3");
    check("then they are here", t.cell(600, 0) + " " + t.cell(5000, 0) + " " + t.cell(9000, 0), "600 5000 9000");
    check("and not asked for again", t.took(), "");

    for (u64 b = 0; b < 70; ++b) (void)t.row_waited(20'000 + b * 256, row, {});
    check("the least lately used are let go of", std::string(t.here(3) ? "kept" : "gone") + (t.here(20'000 + 69 * 256) ? " kept" : " gone"), "gone kept");
    t.took();

    // Ordered anew while a block is on its way: that block is the old order's.
    t.hold(true);
    (void)t.cell(50'000, 0);
    i64 kept = -1;
    std::string why;
    for (int i = 0; i < 2000 && t.took().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    check("ordered", t.reorder({}, {{0, true}}, -1, &kept, &why, {}) ? std::to_string(kept) + " " + std::to_string(t.rows()) + " of " + std::to_string(t.total()) : why, "5 300 of 100000");
    t.hold(false);
    t.settle();
    check("the old order's block is dropped", t.here(50'000) ? "kept" : "dropped", "dropped");
    check("the new one's rows", t.row_waited(299, row, {}) ? row[0] + " number " + std::to_string(t.number(299)) : "none", "1299 number 1299");
    const std::string refused = t.reorder({}, {}, -1, &kept, &why, {}) ? "made" : why;
    check("one that cannot be made leaves the rows", refused + (t.here(299) ? ", here" : ", gone"), "no such column, here");
    std::stop_source stopped;
    stopped.request_stop();
    check("stopped before it began", t.reorder({}, {{0, true}}, -1, &kept, &why, stopped.get_token()) ? "made" : why, "stopped");

    // No rows where there are some: not kept, so asked for again.
    t.none = true;
    check("an answer of none", t.row_waited(3, row, {}) ? row[0] : t.some_there ? "a mistake" : "right", "a mistake");
    t.none = false;
    check("asked again", t.row_waited(3, row, {}) ? row[0] : "none", "1003");

    // Lost: drawn once more, to say so, and not asked for again.
    Played l(1000, [&] { ++told; });
    l.settle();
    told = 0, l.took();
    l.gone = true;
    (void)l.cell(900, 0);
    l.settle();
    check("a table that is lost asks for nothing more", std::to_string(told.load()) + " " + l.took(), "0 ");
    l.gone = false;
    l.hold(true);
    (void)l.cell(900, 0);
    for (int i = 0; i < 2000 && l.took().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    l.gone = true;
    l.hold(false);
    l.settle();
    for (int i = 0; i < 400 && !told; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    check("lost as a block was on its way: drawn, to say so", std::to_string(told.load()), "1");
    if (!failed) std::printf("a table fetched by blocks: ok\n");
    return failed ? 1 : 0;
}
