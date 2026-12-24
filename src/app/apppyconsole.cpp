// The Python console's variables: "Show the Python console's variables"
// has the console's Python (a terminal's: its own prompt, or IPython) run a
// line of blit's that lists the names it has (pyvalue.hpp's _blit_vars,
// from a file of blit's in the temporary folder of the console's machine)
// as CSV; blit waits for the file and opens it as a table, as the
// notebook's Variables table is. Enter on a row has the console write that
// value as a table (as "Show the value at the cursor" does for a notebook)
// and opens it. The line is typed into the console, where it shows.
#include <memory>
#include <unistd.h>

#include <chrono>
#include <thread>

#include "apppyconsole.hpp"
#include "fsio.hpp"
#include "pyvalue.hpp"
#include "remote.hpp"
#include "table.hpp"

namespace blit {

namespace {

// A Python string literal.
std::string py_lit(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\\' || c == '\'') out += '\\', out += c;
        else out += c;
    }
    return out + "'";
}

}  // namespace

// A folder on the console's machine for what passes between them, as blit
// names it ("ssh://host/home/me/.cache/blit" for another's) and as the
// console does: blit's own, not one that others there can write in, as the
// console runs what it finds in it. "" for none (not connected).
static void console_tmp(const std::string& root, std::string* here, std::string* there) {
    if (std::string host, path; split_remote(root, &host, &path)) {
        const std::shared_ptr<Remote> r = remote_for(root, &path);
        *there = r ? r->cache() : std::string();
        *here = there->empty() ? std::string() : remote_prefix(host) + *there;
        return;
    }
    *here = *there = private_tmp();
}

// The console's Python asked to write a file (the line `code`, which writes
// `there`), and `done` given its text once it is written (`here`, as blit
// reads it), or "" after 20 seconds.
void PyConsoleFeature::ask(const std::string& code, const std::string& here, std::function<void(std::string)> done) {
    const std::string* root = workspace_.open_folder();
    const std::string dir = root ? *root : workspace_.default_workdir();
    std::string tmp_here, tmp_there;
    console_tmp(dir, &tmp_here, &tmp_there);
    if (tmp_here.empty()) return status_.notify("The console cannot be asked: no folder to pass its answer in", 1);
    // (blit's helper there: the functions the line calls.)
    std::string err;
    const std::string helper = "/blit-console-" + std::to_string(::getpid()) + ".py";
    if (!fs_write(tmp_here + helper, std::string(kPyVarsWriter) + kPyTableWriter, &err)) return status_.notify("Cannot write blit's helper for the console: " + err, 1);
    std::remove(here.c_str());
    python_.python_send("exec(open(" + py_lit(tmp_there + helper) + ").read()); " + code);
    tasks_.job([here, done = std::move(done)](std::stop_token stop) -> std::function<void()> {
        std::string text;
        for (int i = 0; i < 200 && !stop.stop_requested(); ++i) {
            if (fs_kind(here) == 1 && fs_read(here, &text, 256u << 20)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return [done, text = std::move(text)]() mutable { done(std::move(text)); };
    });
}

void PyConsoleFeature::vars() {
    const std::string* root = workspace_.open_folder();
    std::string tmp_here, tmp_there;
    console_tmp(root ? *root : workspace_.default_workdir(), &tmp_here, &tmp_there);
    static u32 count = 0;
    const std::string name = "/blit-console-vars-" + std::to_string(::getpid()) + "-" + std::to_string(++count) + ".csv";
    status_.notify("Asking the Python console for its variables\xE2\x80\xA6");
    ask("_blit_vars(vars(__import__('__main__')), " + py_lit(tmp_there + name) + ")", tmp_here + name, [this](std::string csv) {
        status_.unnotify("Asking the Python console for its variables\xE2\x80\xA6");
        if (csv.empty()) return status_.notify("The Python console did not answer (busy running something?)", 1);
        size_t n = 0;
        for (const char c : csv) n += c == '\n';
        const std::string title = "Variables: Python console (" + std::to_string(n ? n - 1 : 0) + ")";
        auto make = [csv = std::move(csv)](std::stop_token stop, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> {
            return CsvSource::from_bytes(csv, "variables.csv", stop, {}, why);
        };
        views_.open_table(title, std::move(make), [this](const std::string& var) { value(var); });
    });
}

// A name of the console's as a table (Enter on a row of its variables).
void PyConsoleFeature::value(const std::string& var) {
    const std::string* root = workspace_.open_folder();
    std::string tmp_here, tmp_there;
    console_tmp(root ? *root : workspace_.default_workdir(), &tmp_here, &tmp_there);
    static u32 count = 0;
    const std::string name = "/blit-console-value-" + std::to_string(::getpid()) + "-" + std::to_string(++count) + ".csv";
    const std::string there = py_lit(tmp_there + name);
    status_.notify("Working out " + var + "\xE2\x80\xA6");
    ask("_blit_table(vars(__import__('__main__'))[" + py_lit(var) + "], " + there + " + '.part'); __import__('os').replace(" + there + " + '.part', " + there + ")",
                   tmp_here + name, [this, var, path = tmp_here + name](std::string csv) {
                       status_.unnotify("Working out " + var + "\xE2\x80\xA6");
                       if (csv.empty()) return status_.notify(var + ": not shown as a table (the console says why)", 1);
                       if (!docs_.open_file(path)) return;
                       panels_.retitle_front("Value: " + var);
                   });
}

}  // namespace blit
