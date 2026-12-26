// A kernel's table (src/editor/kerneltable.hpp) whose kernel does not
// answer, as while a long cell runs there: drawing is never held up, what
// waits gives up once it is stopped, and letting go of the table waits for
// nothing (the window did, for up to two minutes). A kernel's stand-in
// answers, or holds an answer up until it is let go of or stopped.
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#include "kerneltable.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

struct Stand {
    std::mutex mu;
    std::condition_variable_any cv;
    bool busy = false;
    int closed = 0;
    std::string last;  // (the last question)

    Kernel::Ask ask() {
        return [this](const std::string& fields, std::string* answer, int ms, const std::stop_token& stop) {
            std::unique_lock lock(mu);
            last = fields;
            if (ms == 0) return ++closed, true;
            cv.wait_for(lock, stop, std::chrono::milliseconds(ms), [&] { return !busy; });
            if (busy) return false;
            const size_t at = fields.find("\"start\":");
            const long from = at == std::string::npos ? 0 : std::atol(fields.c_str() + at + 8);
            std::string rows, numbers;
            for (long r = from; r < from + 256 && r < 1000; ++r) {
                rows += (rows.empty() ? "" : ",") + ("[\"" + std::to_string(r) + "\"]");
                numbers += (numbers.empty() ? "" : ",") + std::to_string(r);
            }
            *answer = "{\"ok\":true,\"rows\":[" + rows + "],\"numbers\":[" + numbers + "],\"total\":1000}";
            return true;
        };
    }
    void set(bool b) {
        {
            std::lock_guard lock(mu);
            busy = b;
        }
        cv.notify_all();
    }
};

static i64 ms_of(const std::function<void()>& what) {
    const auto from = std::chrono::steady_clock::now();
    what();
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count();
}

int main() {
    Stand kernel;
    const std::vector<TableColumn> cols = {{"n", ColType::kInt, 0}};
    auto t = std::make_unique<KernelTable>(kernel.ask(), 7, cols, 1000, [] {}, std::stop_token());
    std::vector<std::string> row;
    check("its first rows are here", t->here(3) && t->cell(3, 0) == "3");
    check("a row farther down, waited for", t->row_waited(600, row, {}) && row.size() == 1 && row[0] == "600");

    kernel.set(true);
    check("a cell running: a row not here is empty, at once", ms_of([&] { check("empty", t->cell(300, 0), ""); }) < 1000);
    check("and is not here", !t->here(300));
    {
        std::stop_source stop;
        std::jthread later([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            stop.request_stop();
        });
        bool got = true;
        check("one waited for gives up once it is stopped", ms_of([&] { got = t->row_waited(900, row, stop.get_token()); }) < 5000 && !got);
    }
    {
        std::stop_source stop;
        stop.request_stop();
        i64 kept = -1;
        std::string why;
        check("an order asked for and stopped is not made", ms_of([&] { check("not made", !t->reorder({}, {{0, true}}, -1, &kept, &why, stop.get_token())); }) < 5000);
        check("nor a column counted", ms_of([&] { (void)t->stats_there(0, stop.get_token()); }) < 5000);
        check("nor anything looked for", ms_of([&] { check("found", t->find_there(0, "x", 0, true, stop.get_token()) < 0); }) < 5000);
    }
    check("let go of while the cell runs: nothing is waited for", ms_of([&] { t.reset(); }) < 5000);
    check("and the kernel told", kernel.closed == 1 && kernel.last.find("7") != std::string::npos);
    if (!failed) std::printf("a kernel's table: ok\n");
    return failed ? 1 : 0;
}
