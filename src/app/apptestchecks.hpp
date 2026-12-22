#pragma once
// The checks of a compiler's test suite (lit with FileCheck, DejaGnu) that
// failed, for the Tests tab (apptest.cpp): each read from what its test
// printed (checkfail.hpp), and shown: the test file at the check's line in
// this split, and in the other what the check looked in, the text it wants
// set above the line that is there instead.
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "checkfail.hpp"
#include "tests.hpp"

namespace blit {

class BufferAccess;
class PanelHost;
class TaskRunner;
class Status;
class LayoutAccess;

class TestChecks {
public:
    TestChecks(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, LayoutAccess& layout)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), layout_(layout) {}

    // Failed tests' outputs and files read on a worker, then kept (each in
    // place of what its test had) and `then` run.
    void read(std::vector<TestCase> failed, std::function<void()> then);
    // A test's failed checks (none: it has none, or they are not read yet).
    const std::vector<CheckFailure>& of(const TestCase& t) const;
    void forget(const TestCase& t) { all_.erase(key(t)); }

    // A failed test's check shown: the one nearest the cursor, where the
    // file in front is the test's; else its first, and asked again (`next`),
    // the one after.
    void show(const TestCase& t, bool next);
    void show_next() {
        if (const TestCase t = shown_; !of(t).empty()) show(t, true);
    }
    bool idle() const { return !asking_ && !reading_; }
    u64 page() const { return page_; }  // (its tab, 0 before one is shown)

private:
    static std::string key(const TestCase& t) { return t.dir + "\n" + t.id; }
    void fill();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    LayoutAccess& layout_;
    std::unordered_map<std::string, std::vector<CheckFailure>> all_;  // (by key)
    TestCase shown_;      // the test whose check the page shows
    size_t which_ = 0;    // and which of its checks
    u64 page_ = 0;
    u32 reading_ = 0;     // (reads under way)
    bool asking_ = false;  // (its output being made again)
};

}  // namespace blit
