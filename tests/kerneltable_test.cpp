// A kernel's table (src/editor/kerneltable.hpp) whose kernel does not
// answer, as while a long cell runs there: drawing is never held up, what
// waits gives up once it is stopped, and letting go of the table waits for
// nothing (the window did, for up to two minutes). A kernel's stand-in
// answers, or holds an answer up until it is let go of or stopped. And the
// filters a kernel is sent, tried there.
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#include "json.hpp"
#include "kerneldata.hpp"
#include "kerneltable.hpp"
#include "process.hpp"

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

// The kernel's side of it (kerneldatapy.cpp's), run by the machine's Python
// over a stand-in for a frame of four rows: an order made after blit gave up
// waiting for it is not the one its rows are then taken in.
static void orders_given_up_on() {
    static const char kOrders[] = R"PY(
class Four:
    names, view = ["n"], None
    def rows(self, start, count):
        at = list(range(4)) if self.view is None else self.view
        return [[str(i)] for i in at[start:start + count]], at[start:start + count]
    def order(self, filters, sort, keep):
        self.view = sorted(range(4), key=lambda i: [(i % 2 if col else i) * (1 if asc else -1) for col, asc in sort])
        return -1
    def groups(self, by, sum, most):
        return [[[str(i)], 1, []] for i in self.view or range(4)]
    def shown(self):
        return 4
grids[7] = Four()
def ask(op, **msg):
    return call("table_" + op, dict(msg, of=7, op="table_" + op))
rows = lambda order: ask("rows", order=order)["numbers"]
said = [rows(0)]
ask("order", order=1, was=0, sort=[[0, False]])
said += [rows(0), rows(1)]
ask("order", order=2, was=1, sort=[[0, True]])
said += [[int(g[0][0]) for g in ask("group", order=1, by=[0], sum=[], most=9)["groups"]]]
ask("order", order=3, was=1, sort=[[1, True], [0, False]])
said += [rows(1), rows(3)]
print(said)
)PY";
    ProcessSpec spec;
    spec.argv = {"python3", "-I", "-"};
    spec.in = spec.out = spec.err = Stdio::kPipe;
    std::string out, err;
    process_run(spec, &out, 60000, {}, std::string(kernel_data_python()) + kOrders, &err);
    check("rows and groups are those of the order named", out + err, "[[0, 1, 2, 3], [0, 1, 2, 3], [3, 2, 1, 0], [3, 2, 1, 0], [3, 2, 1, 0], [2, 0, 3, 1]]\n");
}

// Filters as a kernel is sent them, over the same rows as a file here: a
// pandas frame and an Arrow table give the rows the file's table does.
static void filters_alike() {
    static const char kCsv[] = "name,score,level\nAda,3.5,info\nbob,12,WARN\nCy,,error+2\nada two,7,\nDee (x),0,fatal\n";
    static const char* const kFilters[] = {
        "ada", "score > 3 and not name ~ ^ada", "score != 7", "score = null", "score != null or level = null", "name = ADA", "name ~ Ada", "name ~ ada", "name ~ \\<two\\>",
        "name contains (X", "level >= warning", "level != warning", "!(score < 5 || name contains b)", "name > b", "name = \"null\" or \"12\"",
    };
    Stand kernel;
    std::string why;
    const auto here = CsvSource::from_bytes(kCsv, "t.csv", {}, {}, &why);
    const std::vector<TableColumn>& cols = here->columns();
    KernelTable there(kernel.ask(), 7, cols, 5, [] {}, std::stop_token());
    std::string asked, want;
    for (const char* typed : kFilters) {
        TableFilter f;
        if (!TableFilter::parse_rows(cols, typed, &f, &why)) return check(typed, why, "");
        i64 kept = -1;
        (void)there.reorder({f}, {}, -1, &kept, &why, {});
        const size_t at = kernel.last.find("\"filters\":[");
        check(typed, at != std::string::npos);
        if (at == std::string::npos) return;
        asked += kernel.last.substr(at + 10, kernel.last.rfind(']') + 1 - at - 10) + "\n";
        std::string rows;
        for (const u32 r : table_filter(*here, {f}, {})) rows += (rows.empty() ? "" : " ") + std::to_string(r);
        want += rows + "\n";
    }
    static const char kRun[] = R"PY(
import importlib.util, json, sys
data = {"name": ["Ada", "bob", "Cy", "ada two", "Dee (x)"], "score": [3.5, 12, None, 7, 0], "level": ["info", "WARN", "error+2", None, "fatal"]}
made = []
if importlib.util.find_spec("pandas"):
    import pandas
    made.append(("pandas", lambda: Grid(pandas.DataFrame(data))))
if importlib.util.find_spec("pyarrow"):
    import pyarrow
    made.append(("pyarrow", lambda: ArrowGrid(pyarrow.table(data))))
print(" ".join(n for n, _ in made))
for name, make in made:
    for line in ASKED.splitlines():
        g = make()
        g.order(json.loads(line), [], -1)
        print(" ".join(str(int(i)) for i in (range(5) if g.view is None else g.view)))
)PY";
    ProcessSpec spec;
    spec.argv = {"python3", "-I", "-"};
    spec.in = spec.out = spec.err = Stdio::kPipe;
    std::string out, err;
    process_run(spec, &out, 60000, {}, std::string(kernel_data_python()) + "\nASKED = " + json::quoted(asked) + "\n" + kRun, &err);
    const size_t line = out.find('\n');
    const std::string made = out.substr(0, line);
    std::string all;
    for (size_t i = 0; i < made.size(); ++i)
        if (!i || made[i] == ' ') all += want;
    std::printf("filters in a kernel: tried with %s\n", made.empty() ? "neither pandas nor pyarrow, which are not here" : made.c_str());
    check("the same rows as a file's", (line == std::string::npos ? out : out.substr(line + 1)) + err, all);
}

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

    {
        i64 kept = -1;
        std::string why;
        check("an order", t->reorder({}, {{0, false}}, -1, &kept, &why, {}) && kernel.last.find("\"order\":1,\"was\":0") != std::string::npos);
        check("its rows asked for as of it", t->row_waited(600, row, {}) && kernel.last.find("\"order\":1,") != std::string::npos);
    }
    orders_given_up_on();
    filters_alike();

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
    kernel.set(false);
    check("an order given up on: the rows still of the one before", t->row_waited(900, row, {}) && kernel.last.find("\"order\":1,") != std::string::npos);
    kernel.set(true);
    check("let go of while the cell runs: nothing is waited for", ms_of([&] { t.reset(); }) < 5000);
    check("and the kernel told", kernel.closed == 1 && kernel.last.find("7") != std::string::npos);
    if (!failed) std::printf("a kernel's table: ok\n");
    return failed ? 1 : 0;
}
