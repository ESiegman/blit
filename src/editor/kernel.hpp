#pragma once
// A notebook's kernel: blit's own small Python helper (its text is in
// kernel.cpp, written to blit's cache folder when it is needed) run with
// the project's Python, here or on another machine through blit's agent.
// It runs one cell at a time, in IPython's shell if it can import it (its
// display hooks, rich results, magics, plots), else in plain Python. blit
// and it talk in JSON lines over its standard input and output: blit sends
// a cell's code; it says when the cell starts (and its count), each of its
// outputs as Jupyter's JSON has it, as they come (printed text a few times
// a second), and when it is done.
//
// It is read on a thread of its own, which queues what it says and tells
// whoever started it (notify); poll() on the main thread takes it. Nothing
// on the main thread waits for it: on another machine the connection is
// waited for and the helper started on that thread, and ending it (here,
// its process group killed; there, its program) waits for nothing either.
// The helper ends of itself when its input closes.
//
// It runs under a keeper (kernelkeep.hpp), where there can be one (not on a
// Windows machine, nor with an older agent there): a small process beside
// it that measures each cell, and that, for a kernel to be kept (belongs),
// holds it once blit has gone, for whatever reason, and once the agent there
// has. rejoin() is a Kernel for one of those: what it said since its file
// was last saved comes first, as events that are past, and then it is as
// any. A kernel that is not kept leaves nothing behind.
//
// Another program can be the kernel instead (start_talk: a note's cells),
// with no helper: a shell, Lua, a C or C++ compiler's. celltalk.hpp says what
// is written to it and reads what it prints, given back as the same events.
#include <functional>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "kernelkeep.hpp"

namespace blit {

class CellTalk;  // (celltalk.hpp)

// A SQL cell, as a kernel is asked to run it (sqltext.hpp reads one).
struct KernelSql {
    std::string code;                     // as it is in the file
    std::vector<std::string> statements;  // run in turn: the last one's rows are the cell's
    std::vector<std::string> names;       // the tables they name: each a frame of the kernel's, or of DuckDB's own
    std::vector<std::pair<std::string, std::string>> shared;  // those whose rows are in a buffer: its path
    std::string as;                       // the name its rows are kept under ("" none)
    bool changes = false, counts = false; // the last one gives no rows; it says how many it changed
    u64 most = 1'000'000;                 // the rows kept of a result with no name
    std::string why;                      // it cannot be run: said as its error
};

// A cell that waits for a line to be typed (input(), getpass()), as its
// kernel asked for it (Kernel::Event::kAsks).
struct KernelAsk {
    u64 key = 0;         // the cell's
    i64 number = 0;      // which of the kernel's questions
    std::string prompt;
    bool secret = false; // a password: not shown as it is typed
    u64 since = 0;       // when the cell was asked for, or its last question answered (0: before this blit was here)
};

class Kernel {
public:
    struct Event {
        enum Kind : u8 { kReady, kStart, kOutput, kClear, kDone, kEnded, kValue, kDap,  // (kValue: value()'s answer, its JSON in text; kDap: listen()'s)
                         kCost,       // a cell done took this (cost): just after its kDone
                         kAsked,      // (rejoined, or run while its connection was down) a cell run before: its code in text, its place in count; flag: it is SQL (run_sql)
                         kAsks,       // the cell running waits for a line to be typed (input()): its prompt in text, its number in count; flag: a password
                         kAsksNoMore, // it has it, or was interrupted
                         kWaits,      // (rejoined) one that was to run next, and has not: the same
                         kLive } kind = kEnded;  // (rejoined) that was all: what follows happens now
        u64 cell = 0;   // what blit called the cell it is of
        i64 count = -1;  // kStart, kDone: its execution count
        bool flag = false;  // kReady: in IPython; kClear: only when the next output comes; kDone: it ran without an error;
                            // kEnded: it went with its connection, or with the agent there (on another machine)
        bool saved = false;  // kAsked: its outputs are in the file as it was last saved (they do not come)
        struct Cost {
            double ms = -1;  // how long it ran
            u64 before = 0, most = 0, after = 0;  // the memory of the kernel and all it started, in bytes: as it began, at most, and once done (0: not known)
        } cost;
        std::string text;   // kOutput: the output (its JSON); kReady: Python's version; kEnded: why, if it was not asked to
    };

    Kernel() = default;
    ~Kernel();  // (stop())
    Kernel(const Kernel&) = delete;
    Kernel& operator=(const Kernel&) = delete;

    // Whose it is (before it is started, and as that changes): what it is
    // found again by (its file's path there, its language), whether it is
    // kept once blit has gone, and for how long idle (0: for ever); and
    // whether its memory is worth measuring (a bridge's to a server is not).
    struct Owner {
        std::map<std::string, std::string> labels;
        bool keep = false;
        u64 idle_s = 0;
        bool measure = true;
        bool operator==(const Owner&) const = default;
    };
    void belongs(const Owner& o);
    // The program that keeps kernels here: blit itself (none: they are not
    // kept, nor measured but for the time).
    static void set_keeper(std::string program);
    // The kernels kept here ("") or on the machine a path is on, with a
    // blit or without; and one ended. They wait: a worker's to call.
    static bool kept(const std::string& at, std::vector<KernelKept>* out, std::string* why);
    static bool end_kept(const std::string& at, const std::string& id);
    // One of those joined, `dir` being its folder (here, or on another machine).
    // (`talk`: start_talk's, made with its label "token".)
    void rejoin(const KernelKept& k, const std::string& dir, std::function<void()> notify);
    void rejoin(const KernelKept& k, const std::string& dir, std::function<void()> notify, std::unique_ptr<CellTalk> talk);
    // The file it is for has been saved, with all poll() has given: that
    // need not be held for another blit any longer.
    void saved();
    // The cells that are to run after those it was given, as they are now:
    // it runs them should blit go. (Each is sent with run() all the same.)
    struct Waiting {
        u64 cell = 0;
        std::string code;
        u32 at = 0;
        std::shared_ptr<const KernelSql> sql = {};  // (run_sql's)
    };
    void waiting(const std::vector<Waiting>& cells, u32 columns = 0);
    // Let go of as blit quits: a kept one goes on, any other ends.
    void leave();

    // The helper, run in `dir` with `python` (words for a shell: the
    // project's Python, apppython.cpp) and given the notebook's folder to
    // work in. On another machine (ssh://host/path, docker://...) `python`
    // is as that machine names it (with none, it is chosen there), and the
    // helper is started on the reader's thread: cells asked for meanwhile
    // are sent once it has started.
    // (`exports`: a shell's export lines run before it: the project's environment, projenv.hpp.
    // `wrap`: words the Python is run under, blit.opt.python.kernel_wrap: srun, apptainer exec IMG.)
    bool start(const std::string& python, const std::string& dir, const std::string& notebook_dir, std::function<void()> notify, std::string* err,
               const std::string& exports = {}, const std::vector<std::string>& wrap = {});
    // What a bridge to a Jupyter kernel is to (a kernelspec's name, a
    // server's URL with its token): said first, to a helper started with
    // BLIT_JUPYTER=- in `exports`.
    void jupyter(std::string_view what);
    // Another program in its place, run in `dir` (here, or on another
    // machine) by `command`, for sh. Its cells and variables() work as the
    // helper's do; what else is asked of it is not answered. A cell that
    // ends with another status than 0 gives that as its error. (A cell's
    // count is blit's name for it.)
    bool start_talk(std::unique_ptr<CellTalk> talk, const std::string& command, const std::string& dir, std::function<void()> notify, std::string* err, const std::string& exports = {});
    static std::string talk_token();  // (one no other has: letters and digits)
    // A cell's code run, once those before it have (blit's name for it: `cell`).
    // (reload: its folder's modules changed since, imported again first; at: its place in the file; debug: the debugger dap() began stops it.)
    void run(u64 cell, std::string_view code, u32 columns = 0, bool reload = false, u32 at = 0, bool debug = false);
    // The debugger of its cells: a message of Jupyter's debug protocol to
    // it (the Debug Adapter Protocol's, and dumpCell: celldebug.hpp), and
    // who hears what it says, one at a time. poll() calls that with each
    // (kDap, its JSON in text), and with each cell's end and the kernel's.
    void dap(std::string_view message);
    void listen(std::function<void(const Event&)> heard) { heard_ = std::move(heard); }
    // Python of blit's own run beside the cells' names, which defines
    // answer(names, ask), a function that gives text; `ask` is JSON. poll()
    // calls `then` with the text, or with why there is none.
    using Then = std::function<void(bool ok, const std::string& text)>;
    void python(std::string_view code, std::string_view ask, Then then);
    bool asking() const { return !then_.empty(); }  // (its answer still to come)
    // A SQL cell run by DuckDB in this kernel, over the frames it names
    // (kerneldata.hpp): the same events as a cell's; its end says where its
    // rows are ("result": path, rows, name).
    void run_sql(u64 cell, const KernelSql& q, u32 at = 0);
    // A new name for the buffers that kernels share, to start each of those
    // with (as BLIT_DATA_ID): they are gone once none of them runs.
    static std::string new_data();
    // A name given the rows of a buffer; answered as a value event with
    // "op": "bind". And a buffer's rows as a value (for where blit cannot
    // read it itself: another machine's).
    void bind(u64 id, std::string_view name, std::string_view path);
    void value_of(u64 id, std::string_view expr, std::string_view path);
    // An expression's value, once the cells before it have run, written as a
    // table's CSV where the helper is (a temporary file); the answer comes
    // as a kValue event (its JSON: ok, path, rows, cols, cut; or error).
    void value(u64 id, std::string_view expr);
    // Its variables, as a CSV's text (name, type, shape, value): a value
    // event with "vars": true and "csv".
    void variables(u64 id);
    void doc(u64 id, std::string_view expr);
    // Completions where `pos` is in `code` (a cell's text up to and past
    // the cursor; in characters, not bytes, as "items" has them too), from what the kernel holds: IPython's completer, else
    // rlcompleter's over its names. A kValue event with "complete" and
    // "items" ([start in code, text, type] each).
    void complete(u64 id, std::string_view code, u32 pos);  // (K in a notebook: the value's documentation, pydoc's, as a kValue event with "doc" and "text")
    // fit (a remote kernel's): the array kept there by this id, and only its
    // overview written (every step'th pixel, the step a power of two that
    // brings its larger side to fit or under), "step" in the answer; its
    // parts then asked for by picture_part (rows y0 to y1, columns x0 to x1,
    // every step'th), each answered as a kValue event with "part".
    void picture(u64 id, std::string_view expr, int fit = 0);
    void picture_part(u64 id, u64 of, int y0, int y1, int x0, int x1, int step);  // (an array as a picture: a .npy written, as a kValue event with "picture", "path", "shape", "lo", "hi", "nans"; texdata.hpp reads it)
    // What was typed for the cell that asks (kAsks, its number): a line, or
    // (end) that there is no more, as Ctrl+D says in a terminal.
    void answer(i64 n, std::string_view text, bool end = false);
    // The cell running stopped: Ctrl+C in it (SIGINT to the helper).
    void interrupt();
    std::vector<Event> poll();
    bool ended() const;  // (kEnded is then in what poll() gives, or was)
    i64 pid() const;  // the helper's process, as it says (-1: not yet; on another machine, its there)
    bool remote() const;
    // Let go of: its programs ended, and reaped on a thread of their own.
    void stop();

    // The helper's text (for the tests).
    static std::string_view helper();

    // A question whose answer goes to whoever asked, not to poll(): from
    // any thread, waiting for it (`ms` at most; false then, or when the
    // kernel has ended or ends meanwhile, or once a stop is asked for: a
    // cell running holds the answer up; 0: sent, its answer no one's).
    // `fields` are the request's JSON
    // members without its id ("\"op\":\"table_rows\",\"of\":3"); the
    // answer is the helper's line. Held by what asks (a kernel's table,
    // kerneltable.hpp), it outlives the Kernel.
    using Ask = std::function<bool(const std::string& fields, std::string* answer, int ms, const std::stop_token& stop)>;
    Ask asker() const;

    struct Link;  // (kernel.cpp: its process and pipes, and the thread reading it)

private:
    void begin(std::shared_ptr<Link> l);  // (its reader started)
    void ask(std::string_view op, u64 id, std::string_view name, std::string_view text, const std::string& more = {});
    Owner owner_;
    std::shared_ptr<Link> link_;
    std::function<void(const Event&)> heard_;
    std::map<u64, Then> then_;  // (python()'s, by id)
};

}  // namespace blit
