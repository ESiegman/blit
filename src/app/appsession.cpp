// Sessions: what was open in each project folder, kept so that opening the
// folder again brings it back. The tabs of each split in their order, how
// the window was split and where its dividers were, each file's cursor and
// view and the language chosen for it, the side panel (shown or not, its
// tab, its width), the Build tab's task, the Python chosen for the project,
// and the breakpoints and expressions watched. One small text file
// for each folder, in `sessions` beside `recent` in blit's data folder
// (~/.local/share/blit/sessions), named by a hash of the folder's path; its
// first lines say whose it is and how many tabs it brings back, which is
// all the start screen reads of it.
//
// A window takes a folder's session when the folder is opened to work in:
// from the start screen's Recent, the box that opens folders (d, Cmd+Shift+O),
// `blit DIR`, a new project, or another working tree from the Git tab. It
// is written when blit quits and when another folder is opened that way,
// on a thread of its own; the tab counts Recent shows are read on a
// thread while the window starts. Only a blit
// with a window of its own keeps sessions, as with `recent`, unless
// BLIT_RECENT_FILE names a file for scripted runs (the sessions go beside it).
//
// Also the folder's own: trusting it (its own files wait until it is
// trusted) and .blit/local.lua kept out of git. Layouts by name are the
// workspace's perspectives: appworkspaces.cpp.
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "datafile.hpp"
#include "fnv.hpp"
#include "paths.hpp"
#include "refslot.hpp"
#include "appcommands.hpp"
#include "apparchive.hpp"
#include "appdesktop.hpp"
#include "appdired.hpp"
#include "appforward.hpp"
#include "appkeptkernels.hpp"
#include "appprojfiles.hpp"
#include "appprojects.hpp"
#include "appvim.hpp"
#include "appterm.hpp"
#include "appdebug.hpp"
#include "applsp.hpp"
#include "appmarkdown.hpp"
#include "appnotes.hpp"
#include "appremote.hpp"
#include "apppython.hpp"
#include "apphistory.hpp"
#include "apprecovery.hpp"
#include "appscratch.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "appnotebook.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "treehost.hpp"
#include "scriptdoc.hpp"
#include "luaapi.hpp"
#include "scripthooks.hpp"
#include "safewrite.hpp"
#include "trust.hpp"
#include "bazel.hpp"
#include "termtabs.hpp"
#include "unsaved.hpp"
#include "throwaway.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr std::string_view kFirstLine = "blit session 1";

// The folder sessions are kept in, and the list of what was opened lately,
// or nothing if this run keeps none (see the top of the file, and recent_file()
// in appstart.cpp, whose rule this is).
std::string recent_path(const Options& opt) {
    if (const char* p = std::getenv("BLIT_RECENT_FILE"); p && *p) return opt.notes ? recent_of_notes(p) : p;
    if (opt.bench || opt.script || opt.shot || opt.off_w > 0) return {};
    return opt.notes ? recent_of_notes(grammar_dir() + "/recent") : grammar_dir() + "/recent";
}

// A file's path with the folders to it as the system names them (/private/tmp
// for /tmp, a linked folder by where it is), the file's own name kept (a
// link in the folder is the folder's). One on another machine, or whose
// folder is not there, as it is.
std::string real_place(const std::string& path) {
    if (path.empty() || is_remote(path)) return path;
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return path;
    char real[PATH_MAX];
    if (!::realpath(slash == 0 ? "/" : path.substr(0, slash).c_str(), real)) return path;
    const std::string up = real;
    return (up == "/" ? std::string() : up) + path.substr(slash);
}

std::string sessions_dir(const Options& opt) {
    const std::string recent = recent_path(opt);
    if (recent.empty()) return {};
    const size_t slash = recent.find_last_of('/');
    return (slash == std::string::npos ? std::string(".") : recent.substr(0, slash)) + "/sessions";
}

// A folder's file: its path's hash, so that any path makes a name.
std::string session_file(const std::string& dir, const std::string& folder) {
    const u64 h = fnv1a(folder, kFnvShortStart);
    char name[24];
    std::snprintf(name, sizeof name, "/%016llx", static_cast<unsigned long long>(h));
    return dir + name;
}

// Its unsaved snapshots' folder (unsaved.hpp).
std::string snap_dir(const std::string& dir, const std::string& folder) { return session_file(dir, folder) + ".unsaved"; }

// Its Vim state's (registers, marks, history, jumps: Vim::state_text), beside it.
std::string vim_state_file(const std::string& dir, const std::string& folder) { return session_file(dir, folder) + ".vim"; }

// A folder as sessions know it: whole, with no ".." in it (trust.hpp) and
// no slash at its end.
std::string folder_key(const std::string& path) {
    return trust_key(full_path(path));
}

// (Plain C library calls: this one also runs on a thread before SDL is up.)
std::string read_file(const std::string& path) {
    std::string out;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

// A file written whole: beside itself, on the disk, then put in its place,
// so that a crash, a power cut or a full disk as it is written leaves the
// one before, never half of one nor an empty one (App::state_file_write).
bool write_whole(const std::string& path, std::string_view text) {
    std::string err;
    if (const size_t slash = path.find_last_of('/'); slash != std::string::npos && !fs_mkdirs(path.substr(0, slash), &err)) return false;  // (and the folders above it)
    return safe_write(path, text, &err, SafeWrite::kForce) == SafeWrite::kOpen;
}

std::vector<std::string_view> fields(std::string_view line, size_t most) {
    std::vector<std::string_view> out;
    while (out.size() + 1 < most) {
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos) break;
        out.push_back(line.substr(0, tab));
        line.remove_prefix(tab + 1);
    }
    out.push_back(line);
    return out;
}

double number(std::string_view s) { return std::strtod(std::string(s).c_str(), nullptr); }

// How many tabs a session brings back, from its first lines; -1 if it is
// not this folder's (or not a session).
int header_tabs(std::string_view text, const std::string& folder) {
    bool ours = false;
    for (int i = 0; i < 3 && !text.empty(); ++i) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (i == 0 && line != kFirstLine) return -1;
        if (line.starts_with("folder\t")) ours = line.substr(7) == folder;
        if (line.starts_with("tabs\t") && ours) return static_cast<int>(number(line.substr(5)));
    }
    return -1;
}

}  // namespace

// One folder's session, as read.
struct App::Session {
    struct File {
        std::string path;
        u64 line = 0;            // the cursor: its line from 0, and the byte in that line
        u32 col = 0;
        double top = 0, left = 0;  // the view: the line at its top (and the part through it: 5.5 is halfway), columns across
    };
    // How the window was split (as SplitNode), each split's files.
    struct Node {
        bool leaf = true, side_by_side = true;
        float share = 0.5f;
        std::unique_ptr<Node> a, b;
        std::vector<File> files;
        size_t front = 0;
        bool focused = false;
        int zoom = 0;  // (its own text size: points more than the window's)
        SplitLock lock;  // (its width or height locked, in cells)
    };
    std::string folder;
    bool panel = false, panel_open = false;
    std::string panel_tab, build, problems;
    int panel_cols = 0;
    std::vector<std::string> debug;  // the breakpoints and the expressions watched, a line each
    std::map<std::string, std::string> langs;  // the language chosen for a file (from the status bar), by its path
    std::vector<std::pair<std::string, std::string>> python;  // the Python chosen for a project (or a subproject): its folder, the Python
    std::vector<std::string> pins;  // the files pinned, in order
    RefSlot ref;  // what was pinned in the reference slot (appreference.cpp)
    std::map<std::string, FileUse> uses;  // the files used lately (Go to file's ranking), by path
    std::map<std::string, std::vector<std::pair<u64, u64>>> folds;  // each file's folds closed: their header lines and last lines (from 0), by path
    std::vector<std::string> terms;  // the folders the terminals' shells were in, in their order
    std::vector<std::string> term_ids;  // (as long) and each one's number, if it was left running ("": it was not): termkeep.hpp
    std::vector<std::string> term_names;  // (as long) and the name each was given ("": none)
    std::vector<std::pair<std::string, std::string>> forwards;  // the ports of other machines reached: the machine, and what as "Reach a port…" takes it
    std::vector<std::string> roots;  // the session's other folders, beside the first (appprojects.cpp)
    std::map<std::string, std::vector<std::string>> run_args;  // the arguments each run configuration was run with ("Run with arguments…"), newest first
    std::vector<std::pair<std::string, std::string>> paths;  // the paths printed mapped to the project's (the debugger's sources chosen)
    std::vector<UnsavedText> snaps;  // unsaved snapshots, as sessions named them before they had lists of their own (unsaved.hpp)
    std::unique_ptr<Node> root;

    // Reads one; false if it is not a session of this folder.
    bool parse(std::string_view text, const std::string& want) {
        std::string term_kept, term_name;  // (the number and the name of the terminal the next line is of)
        std::vector<std::string_view> lines;
        while (!text.empty()) {
            const size_t nl = text.find('\n');
            lines.push_back(text.substr(0, nl));
            text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        }
        if (lines.empty() || lines[0] != kFirstLine) return false;
        size_t i = 1;
        for (; i < lines.size(); ++i) {  // what comes before the splits (lines not known are left alone: a later blit's)
            const std::string_view l = lines[i];
            if (l.starts_with("H\t") || l.starts_with("V\t") || l.starts_with("pane\t")) break;
            const std::vector<std::string_view> f = fields(l, 4);
            if (f[0] == "folder" && f.size() == 2) folder = f[1];
            if (f[0] == "panel" && f.size() == 4) panel = true, panel_open = f[1] == "1", panel_tab = f[2], panel_cols = static_cast<int>(number(f[3]));
            if (f[0] == "problems" && l.size() > 9) problems = l.substr(9);  // (what the Problems tab hides: ProblemFilter reads it)
            if (f[0] == "build" && l.size() > 6) build = l.substr(6);  // (the task's key, which has a tab in it)
            if (f[0] == "break" || f[0] == "breakoff" || f[0] == "function" || f[0] == "watch" || f[0] == "valfmt" || f[0] == "exception" || f[0] == "console") debug.emplace_back(l);  // (appdebug.cpp reads them)
            if (f[0] == "lang" && f.size() >= 3) langs[std::string(fields(l, 3)[2])] = f[1];  // lang, the language, the path (last: it may have tabs)
            if (f[0] == "python" && f.size() >= 3) python.emplace_back(f[1], fields(l, 3)[2]);  // python, the folder, the Python (a command may have tabs)
            if (f[0] == "ref" || f[0] == "reffront") ref.line(l);  // the reference slot's (refslot.hpp)
            if (f[0] == "pin" && f.size() >= 2 && pins.size() < 4) pins.emplace_back(fields(l, 2)[1]);  // pin, the path (it may have tabs)
            if (UnsavedText t; f[0] == "snap" && unsaved_line_read(l, &t)) snaps.push_back(std::move(t));
            if (f[0] == "fold" && f.size() >= 3) {  // fold, its folds (HEADER-LAST, commas between), the path (last: it may have tabs)
                const std::vector<std::string_view> x = fields(l, 3);
                std::vector<std::pair<u64, u64>>& list = folds[std::string(x[2])];
                for (std::string_view rest = x[1]; !rest.empty();) {
                    const size_t comma = rest.find(',');
                    const std::string_view one = rest.substr(0, comma);
                    rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
                    if (const size_t dash = one.find('-'); dash != std::string_view::npos)
                        list.emplace_back(static_cast<u64>(std::max(0.0, number(one.substr(0, dash)))), static_cast<u64>(std::max(0.0, number(one.substr(dash + 1)))));
                }
            }
            if (f[0] == "termkept" && f.size() >= 2) term_kept = f[1];  // termkept, the number of the next line's terminal
            if (f[0] == "termname" && f.size() >= 2) term_name = fields(l, 2)[1];  // termname, the name the next line's terminal was given
            if (f[0] == "forward" && f.size() >= 3 && forwards.size() < 64) forwards.emplace_back(f[1], fields(l, 3)[2]);  // forward, the machine, the ports
            if (f[0] == "term" && f.size() >= 2 && terms.size() < 16)  // term, the folder (it may have tabs)
                terms.emplace_back(fields(l, 2)[1]), term_ids.emplace_back(std::exchange(term_kept, {})), term_names.emplace_back(std::exchange(term_name, {}));
            if (f[0] == "root" && f.size() >= 2 && roots.size() < 32) roots.emplace_back(fields(l, 2)[1]);  // root, another folder of the session (it may have tabs)
            if (f[0] == "runargs" && f.size() >= 2) {  // runargs, the configuration, its arguments (last: they may have tabs), newest first
                const std::vector<std::string_view> x = fields(l, 3);
                if (x.size() == 3 && run_args[std::string(x[1])].size() < 12) run_args[std::string(x[1])].emplace_back(x[2]);
                else if (x.size() == 2) run_args[std::string(x[1])].emplace_back();
            }
            if (f[0] == "pathmap" && f.size() >= 3) paths.emplace_back(f[1], fields(l, 3)[2]);  // pathmap, the prefix printed, the folder here
            if (f[0] == "used" && f.size() == 4 && !f[3].empty())  // used, how many times, when last (seconds since 1970), the path
                uses[std::string(f[3])] = {static_cast<u32>(std::max(0.0, number(f[1]))), static_cast<i64>(number(f[2]))};
        }
        if (folder != want) return false;
        root = node(lines, i);
        return true;
    }
    static std::unique_ptr<Node> node(const std::vector<std::string_view>& lines, size_t& i) {
        if (i >= lines.size()) return nullptr;
        const std::vector<std::string_view> f = fields(lines[i], 3);
        auto n = std::make_unique<Node>();
        if ((f[0] == "H" || f[0] == "V") && f.size() >= 2) {
            ++i;
            n->leaf = false;
            n->side_by_side = f[0] == "H";
            n->share = std::clamp(static_cast<float>(number(f[1])), 0.15f, 0.85f);  // (never a split of two rows, a stop shown where it cannot be read)
            n->a = node(lines, i);
            n->b = node(lines, i);
            if (!n->a || !n->b) return std::move(n->a ? n->a : n->b);  // (half a split: what there is)
            return n;
        }
        if (f[0] != "pane") return nullptr;
        const std::vector<std::string_view> p = fields(lines[i], 5);
        n->front = p.size() > 1 ? static_cast<size_t>(number(p[1])) : 0;
        n->focused = p.size() > 2 && p[2] == "1";
        n->zoom = p.size() > 3 ? static_cast<int>(number(p[3])) : 0;
        if (const size_t x = p.size() > 4 ? p[4].find('x') : std::string_view::npos; x != std::string_view::npos) {  // (COLUMNSxROWS; 0: not locked)
            auto cells = [](std::string_view s) { return static_cast<float>(std::clamp(number(s), 0.0, 10000.0)); };
            n->lock = {cells(p[4].substr(0, x)), cells(p[4].substr(x + 1))};
        }
        for (++i; i < lines.size() && lines[i].starts_with("file\t"); ++i) {
            const std::vector<std::string_view> x = fields(lines[i], 6);  // file, line, column, top, left, the path (last: it may have tabs)
            if (x.size() < 6 || x[5].empty()) continue;
            File file;
            file.line = static_cast<u64>(std::max(0.0, number(x[1])));
            file.col = static_cast<u32>(std::max(0.0, number(x[2])));
            file.top = std::max(0.0, number(x[3]));
            file.left = std::max(0.0, number(x[4]));
            file.path = x[5];
            n->files.push_back(std::move(file));
        }
        return n;
    }
    // Leaves out a file that is gone (or is a folder now), and a file its
    // split had already (another split may show it too: two views of it); a
    // split left with none goes, and its other half takes its room. The
    // files left (`seen`: every file kept, once).
    static size_t prune(std::unique_ptr<Node>& n, std::set<std::string>& seen) {
        if (!n) return 0;
        if (!n->leaf) {
            const size_t a = prune(n->a, seen), b = prune(n->b, seen);
            if (!a || !b) n = std::move(a ? n->a : n->b);
            return a + b;
        }
        const File* front = n->front < n->files.size() ? &n->files[n->front] : nullptr;
        const std::string front_path = front ? front->path : std::string();
        std::set<std::string> here;
        std::erase_if(n->files, [&](const File& f) {
            if (here.contains(f.path)) return true;
            if (!is_remote(f.path) && !script_address(f.path)) {  // (another machine's, a script's: found out when it is read)
                struct stat st;
                if (::stat(f.path.c_str(), &st) != 0 || (S_ISDIR(st.st_mode) && !is_array_folder(f.path))) return true;
            }
            here.insert(f.path);
            seen.insert(f.path);
            return false;
        });
        n->front = 0;
        for (size_t k = 0; k < n->files.size(); ++k)
            if (n->files[k].path == front_path) n->front = k;
        if (n->files.empty()) n.reset();
        return n ? n->files.size() : 0;
    }
};

struct App::SessionUi {
    std::string dir;     // where sessions are kept ("": this run keeps none)
    std::string loose;   // the snapshots of what is in no project folder's session: a window's with no folder, the scratch tabs
    std::string recent;  // and the list of what was opened lately
    std::string folder;  // the project folder whose session this window holds ("": none)
    std::map<std::string, int> tabs;           // each folder's tab count, as Recent shows it
    std::map<std::string, std::string> wrote;  // what this run last wrote for a folder (newer than its file while that is on its way)
    std::map<std::string, std::string> vim_wrote;  // and of its Vim state
    // The unsaved snapshots (unsaved.hpp): each tab's file, the folder of
    // snapshots it is in, and the revision of its text it was written at.
    struct Kept {
        std::string name, dir;
        u64 rev = 0;
        u64 at_ns = 0;  // (when its text was last taken: one over 64 MB is taken once a minute at most)
    };
    std::map<u64, Kept> snaps;
    // The folders this run has snapshots in: its list there as last
    // written, and the files taken over from runs that ended (gone once
    // what was in them is in the list).
    struct SnapFolder {
        std::string list;
        bool written = false;  // (the list is on disk so)
        std::set<std::string> taken;
    };
    std::map<std::string, SnapFolder> snap_folders;
    bool snap_failed = false;  // (the last could not be written: said once, until one is)
    // Another machine's files' snapshots, waiting for their files to come
    // (snap_remote_opened): each one's text, and where it was.
    struct Waiting {
        UnsavedText was;
        std::string text;
        Kept kept;  // (its file as this run's, once written)
        bool asked_for = false;  // (it was to be saved, and could not be: kept even if the unsaved changes are not)
    };
    std::vector<Waiting> waiting;
    std::map<u64, Kept> unwritten;  // (those of saves on their way to other machines: RemoteFeature::unwritten)
    std::map<u64, Kept> held;  // (those of the review of recovered text: RecoveryFeature::held)
    u64 snap_seq = 0;
    // Files from another machine still on their way: the view to give each when it is here.
    std::map<u64, std::pair<double, double>> views;
    std::string dropped_why;  // what was last said of one that could not be read (said once)

    // The tab counts of the folders in `recent`, read on a thread.
    std::map<std::string, int> fetched;  // (the thread's until `ready`)
    std::atomic<bool> ready{false};
    bool fetching = false;
    std::jthread fetcher;

    // Sessions written on a thread of their own, in turn; all of them are
    // written before it ends (blit quitting waits for that).
    std::mutex mu;
    std::condition_variable_any cv;
    // (mu) a file and its text, or something else to do in turn (`run`).
    struct Job {
        std::string file, text;
        std::function<void()> run;
    };
    std::deque<Job> jobs;
    bool working = false;  // (mu) one taken off and being done
    std::jthread writer;  // (last: stopped and joined first)

    bool idle() {
        std::lock_guard lock(mu);
        return jobs.empty() && !working;
    }

    // wake: the start screen is drawn again when they are in (user event
    // 19). Not at startup: SDL is starting meanwhile; start_init() waits.
    void fetch(bool wake) {
        if (fetching || dir.empty()) return;
        fetching = true;
        fetcher = jthread_start([this, wake, recent_file = recent, sessions = dir] {
            std::map<std::string, int> got;
            const std::string list = read_file(recent_file);
            std::string_view all = list;
            while (!all.empty()) {
                const size_t nl = all.find('\n');
                const std::string_view line = all.substr(0, nl);
                all = nl == std::string_view::npos ? std::string_view{} : all.substr(nl + 1);
                if (line.size() <= 2 || !line.starts_with("d\t")) continue;
                const std::string path(line.substr(2));
                const std::string text = read_file(session_file(sessions, path));
                if (const int n = header_tabs(text, path); n >= 0) got[path] = n;
            }
            fetched = std::move(got);
            ready = true;
            if (!wake) return;
            post_wake(Wake::kStart);
        });
    }

    void write(std::string file, std::string text) {
        {
            std::lock_guard lock(mu);
            std::erase_if(jobs, [&](const Job& j) { return !j.run && j.file == file; });  // (only the newest of a folder's matters)
            jobs.push_back({std::move(file), std::move(text), nullptr});
        }
        start();
    }
    void run(std::function<void()> f) {
        {
            std::lock_guard lock(mu);
            jobs.push_back({{}, {}, std::move(f)});
        }
        start();
    }
    void start() {
        if (!writer.joinable())
            writer = jthread_start([this](std::stop_token stop) {
                for (;;) {
                    Job job;
                    {
                        std::unique_lock lock(mu);
                        cv.wait(lock, stop, [&] { return !jobs.empty(); });
                        if (jobs.empty()) return;  // (asked to stop, and nothing is left)
                        job = std::move(jobs.front());
                        jobs.pop_front();
                        working = true;
                    }
                    if (job.run) job.run();
                    else write_whole(job.file, job.text);
                    std::lock_guard lock(mu);
                    working = false;
                }
            });
        cv.notify_one();
    }
};

// A state file of blit's (a session, an undo history, the working sets)
// written whole (write_whole).
bool App::state_file_write(const std::string& path, std::string_view text) { return write_whole(path, text); }

// Something done in turn on the session's writer thread (quitting waits
// for it), not on the main thread; here and now before there is one.
void App::state_run(std::function<void()> f) {
    if (session_) session_->run(std::move(f));
    else f();
}

// A state file written on the writer (state_file_write), only the newest
// text for a file still waiting its turn written.
void App::state_write(std::string file, std::string text) {
    if (session_) session_->write(std::move(file), std::move(text));
    else state_file_write(file, text);
}

// A state file two blits may have open: read again there, made with what it
// has now, and written while the other waits (a moment at most: it may be
// stopped, or the disk without locks).
void App::state_merge(std::string file, std::function<std::string(std::string_view was)> with) {
    state_run([file = std::move(file), with = std::move(with)] {
        std::string err;
        if (const size_t slash = file.find_last_of('/'); slash != std::string::npos && !fs_mkdirs(file.substr(0, slash), &err)) return;
        const int lock = ::open((file + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        for (int i = 0; lock >= 0 && i < 50 && ::flock(lock, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK; ++i) ::usleep(5'000);
        std::string was;
        (void)fs_read(file, &was);
        state_file_write(file, with(was));
        if (lock >= 0) ::close(lock);
    });
}

void App::session_create() {
    session_ = std::make_shared<SessionUi>();
    SessionUi& u = *session_;
    u.dir = sessions_dir(opt_);
    if (!u.dir.empty()) history().discarded = recovery().folder = u.dir + "/discarded";
    recovery().changed = [this] { snap_soon(); };
    remote().unwritten_changed = [this] { snap_soon(); };
    if (!u.dir.empty()) u.loose = u.dir + (opt_.notes ? "/notes.unsaved" : "/loose.unsaved");
    u.recent = recent_path(opt_);
    // The start screen will show Recent: its folders' tab counts are read
    // while the window starts, ready for its first frame.
    if (cfg_.restore && cfg_.start_screen && !opt_.file && !opt_.info) u.fetch(false);
}

// wait: for the counts being read (start_init(), before the first frame;
// they have had the window's whole start to come in). Else never waits.
int App::session_tabs(const std::string& dir, bool wait) {
    SessionUi& u = *session_;
    if (!cfg_.restore || u.dir.empty()) return -1;
    if (!u.fetching) u.fetch(true);  // (they come in a moment, and the start screen is drawn again)
    if ((u.ready || wait) && u.fetcher.joinable()) {
        u.fetcher.join();
        for (auto& [folder, n] : u.fetched) u.tabs.try_emplace(folder, n);  // (what this run wrote is newer)
        u.fetched.clear();
        ++session_gen_;
    }
    const auto it = u.tabs.find(dir);
    return it == u.tabs.end() ? -1 : it->second;
}

const std::string& App::session_folder() const { return session_->folder; }

// A folder opened to work in. The folder the window had keeps its session;
// this one's comes back, if it has one and this one is not already the
// window's. True if it came back.
bool App::project_open(const std::string& path) {
    SessionUi& u = *session_;
    const std::string dir = folder_key(path);
    if (dir.empty()) return false;
    if (tree_address(dir)) return browse_tree(dir), false;  // (a commit or an image: beside the project, which stays)
    remote().unreached_drop(dir);
    const bool same = dir == u.folder;
    if (!same) {
        session_save();
        snap_soon();  // (what is unsaved and stays in the window: kept with this folder now)
    }
    panel_set_workdir(dir);
    recent_add(dir, true);
    if (same) return false;
    forwards().ports_watch();  // (this folder's machine's, or none)
    if (panel_has_extras()) panel_extras_set({});  // (the last folder's others: kept in its session; this one's come with it)
    const std::string was = u.folder;
    u.folder = dir;
    pins_.clear();  // (the last folder's: kept in its session)
    run_args_.clear(), path_learned_.clear(), path_chosen_.clear();  // (and these)
    // (Its breakpoints and watches too: another project's main.c stopped in
    // this one's, matched by the file's name, and a folder with no session
    // kept the last folder's.)
    debug().session_take({});
    problems_keep({});  // (what its Problems tab hides, too)
    std::erase_if(uses_, [&](const auto& kv) { return !kv.first.starts_with(dir + "/"); });
    if (!cfg_.restore || u.dir.empty()) return false;
    // Its Vim state (registers, marks, history, jumps), if it has one: before
    // its files come back, so that their marks are there when they do.
    if (cfg_.modal) {
        const auto vim_wrote = u.vim_wrote.find(dir);
        const std::string vim = vim_wrote != u.vim_wrote.end() ? vim_wrote->second : read_file(vim_state_file(u.dir, dir));
        if (!vim.empty()) modal().state_take(vim);
    }
    const auto wrote = u.wrote.find(dir);
    const std::string text = wrote != u.wrote.end() ? wrote->second : read_file(session_file(u.dir, dir));
    Session st;
    if (text.empty() || !st.parse(text, dir)) {
        // (None for it: the last folder's files go, kept in its session, as
        // another folder's session would have them go; what must stay stays.)
        if (!was.empty() && !restoring_) session_leave(was, dir);
        snap_restore(snap_dir(u.dir, dir), {});  // (texts a crash left all the same, before its first session was written)
        const std::vector<std::string> none;
        term_restore(none, &none, none, false);  // (what was left running with it open is its own all the same)
        return false;
    }
    const OpenScope why(*this, OpenBy::kSession, {}, "blit.opt.editor.restore = false");
    // (One with no files, as a folder's is where every tab was closed: the
    // last folder's go all the same.)
    std::set<std::string> seen;
    if (Session::prune(st.root, seen) == 0 && !was.empty() && !restoring_) session_leave(was, dir);
    session_apply(st);
    snap_restore(snap_dir(u.dir, dir), st.snaps);
    return true;
}

// ---------------------------------------------------------------- writing

// The window as a session: a line for each split and each of its files,
// in the order of the tree (a split of two, then its halves).
std::string App::session_text() {
    SessionUi& u = *session_;
    size_t count = 0;
    // (A document a script provides: by its address, asked for again.)
    auto kept = [](const Doc& d) { return !d.given.empty() || (!d.ed.path.empty() && d.title.empty() && d.ed.path.find('\n') == std::string::npos); };
    auto address_of = [](const Doc& d) { return d.given.empty() ? full_path(d.ed.path) : d.given; };
    auto emit = [&](auto&& self, const SplitNode* n) -> std::string {
        if (!n) return {};
        if (!n->pane) {
            const std::string a = self(self, n->a.get()), b = self(self, n->b.get());
            if (a.empty() || b.empty()) return a + b;  // (a split with nothing to keep: its other half has the room)
            char head[32];
            std::snprintf(head, sizeof head, "%c\t%.4f\n", n->side_by_side ? 'H' : 'V', static_cast<double>(n->share));
            return head + a + b;
        }
        const Pane& p = *n->pane;
        if (&p == ref_pane()) return {};  // (the reference slot: its own lines, below)
        const double ch = font_ ? pane_font(p).cell_h() : 1, cw = font_ ? pane_font(p).cell_w() : 1;  // (a zoomed split's own cells)
        std::string files;
        size_t shown = 0, front = 0;
        for (size_t i = 0; i < p.docs.size(); ++i) {
            const Doc& d = *p.docs[i];
            if (!kept(d)) continue;
            if (i <= p.tab) front = shown;
            u64 line = 0, col = 0;
            const auto kept_here = p.places.find(d.id);
            const bool own = kept_here != p.places.end() && kept_here->second.scrolled;  // (a file another split shows too: its view here)
            double top = (&d == p.doc ? p.target_y : own ? kept_here->second.scroll_y : d.scroll_y) / ch,
                   left = (&d == p.doc ? p.target_x : own ? kept_here->second.scroll_x : d.scroll_x) / cw;
            if (d.loading) {  // (on its way from another machine: where it is to go)
                if (d.goto_line != ~0ull) line = d.goto_line, col = d.goto_col;
                if (const auto v = u.views.find(d.id); v != u.views.end()) top = v->second.first, left = v->second.second;
            } else if (!d.image && !d.pdf && !d.table && !d.pcap) {
                const u64 cur = std::min(caret_in(p, d).cursor, d.ed.buf.size());
                line = d.ed.buf.line_of(cur);
                col = cur - d.ed.buf.line_start(line);
                top = view_line(p, d, top);  // (rows are lines only where nothing wraps or is folded)
            }
            char nums[96];
            std::snprintf(nums, sizeof nums, "file\t%llu\t%llu\t%.2f\t%.2f\t", static_cast<unsigned long long>(line), static_cast<unsigned long long>(col),
                          std::max(0.0, top), std::max(0.0, left));
            files += nums + address_of(d) + "\n";
            ++shown;
        }
        if (!shown) return {};
        count += shown;
        // (A split zoomed to a size of its own: the points more or fewer than the window's. One locked: its columns and rows.)
        char locked[48] = "";
        if (p.lock.any()) std::snprintf(locked, sizeof locked, "\t%.2fx%.2f", static_cast<double>(p.lock.cols), static_cast<double>(p.lock.rows));
        return "pane\t" + std::to_string(front) + "\t" + (n->pane == pane_ ? "1" : "0") + (p.zoom || p.lock.any() ? "\t" + std::to_string(p.zoom) : std::string()) + locked + "\n" + files;
    };
    std::string splits = emit(emit, split_.get());
    for (const std::unique_ptr<AppWindow>& w : windows_) {  // (another window's splits come back beside the first window's: appwindows.cpp)
        const std::string more = w->split ? emit(emit, w->split.get()) : std::string();
        if (!more.empty()) splits = splits.empty() ? more : "H\t0.5000\n" + splits + more;
    }
    bool open = false;
    std::string tab;
    int cols = 0;
    panel_session(&open, &tab, &cols);
    std::string out = std::string(kFirstLine) + "\nfolder\t" + u.folder + "\ntabs\t" + std::to_string(count) + "\n";
    out += "panel\t" + std::string(open ? "1" : "0") + "\t" + tab + "\t" + std::to_string(cols) + "\n";
    for (const std::string& more : panel_extras())
        if (more.find('\n') == std::string::npos) out += "root\t" + more + "\n";
    if (const std::string build = build_chosen(); !build_chosen_auto() && !build.empty() && build.find('\n') == std::string::npos) out += "build\t" + build + "\n";
    if (const std::string hides = problems_kept(); !hides.empty()) out += "problems\t" + hides + "\n";
    out += ref_text();  // (what is pinned in the reference slot)
    out += dbg().debug_session_text();
    out += python().session_text(u.folder);
    // The files pinned, and those of the folder used lately (Go to file's ranking).
    for (const std::string& pin : pins_)
        if (pin.find('\n') == std::string::npos) out += "pin\t" + pin + "\n";
    for (const auto& [path, use] : uses_)
        if (path.starts_with(u.folder + "/") && path.find('\n') == std::string::npos)
            out += "used\t" + std::to_string(use.count) + "\t" + std::to_string(use.when) + "\t" + path + "\n";
    // Each file's folds closed (once: a file may be in two splits).
    std::set<std::string> folded;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (!kept(*d) || d->folds.empty() || d->loading || !folded.insert(address_of(*d)).second) continue;
            d->folds.sync(d->ed.buf, d->ed.revision());
            std::string list;
            for (const Folds::Fold& f : d->folds.all())
                list += (list.empty() ? "" : ",") + std::to_string(d->ed.buf.line_of(f.head)) + "-" + std::to_string(d->ed.buf.line_of(f.end));
            if (!list.empty()) out += "fold\t" + list + "\t" + address_of(*d) + "\n";
        }
    // The terminals' shells (not a task's, a monitor's, a followed file's or
    // the Python console), by the folder each is in now: opened there again.
    for (Doc* d : terms().all())
        if (!TermTabs::keep(*d->term) && !TermTabs::follow(*d->term) && !TermTabs::stream(*d->term) && !TermTabs::python(*d->term) && !TermTabs::ended(*d->term))
            if (const std::string dir = TermTabs::cwd_now(*d->term); !dir.empty() && dir.find('\n') == std::string::npos) {
                if (const std::string id = TermTabs::kept_id(*d->term); !id.empty()) out += "termkept\t" + id + "\n";
                if (!d->title_own.empty()) out += "termname\t" + d->title + "\n";
                out += "term\t" + dir + "\n";
            }
    // The ports of other machines reached from here.
    for (const auto& [host, spec] : forwards().reached(u.folder)) out += "forward\t" + host + "\t" + spec + "\n";
    // The arguments each run configuration was run with.
    for (const auto& [config, list] : run_args_)
        if (config.find_first_of("\t\n") == std::string::npos)
            for (const std::string& a : list)
                if (a.find('\n') == std::string::npos) out += "runargs\t" + config + "\t" + a + "\n";
    // The sources the debugger was told where they are here.
    for (const auto& [from, to] : path_learned_)
        if (from.find_first_of("\t\n") == std::string::npos && to.find('\n') == std::string::npos && path_chosen_.contains(from)) out += "pathmap\t" + from + "\t" + to + "\n";
    // The languages chosen for files, each once (a file may be in two splits).
    std::set<std::string> said;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (kept(*d) && !d->lang.empty() && d->lang.find_first_of("\t\n") == std::string::npos && said.insert(address_of(*d)).second)
                out += "lang\t" + d->lang + "\t" + address_of(*d) + "\n";
    return out + splits;
}

// ---------------------------------------------------------------- layouts

// A layout by name (layouts by name, below): of a session's lines, those
// of the arrangement (the splits, their files, the side panel), and
// whether the terminals' split is on show.
std::string App::layout_text() {
    const std::string all = session_text();
    std::string head, splits;
    for (size_t at = 0; at < all.size();) {
        size_t nl = all.find('\n', at);
        if (nl == std::string::npos) nl = all.size();
        const std::string_view l(all.data() + at, nl - at);
        at = nl + 1;
        if (l == kFirstLine || l.starts_with("folder\t") || l.starts_with("panel\t") || l.starts_with("ref\t") || l.starts_with("reffront\t")) head += std::string(l) + "\n";
        else if (l.starts_with("H\t") || l.starts_with("V\t") || l.starts_with("pane\t") || l.starts_with("file\t")) splits += std::string(l) + "\n";
    }
    return head + "dock\t" + (dock_pane() && !dock_pane()->floating ? "1" : "0") + "\n" + splits;
}

// A layout put in place: its splits and their files (those open and not in
// it stay, in the split with the keyboard), the side panel, the terminals'.
bool App::layout_apply_text(const std::string& text) {
    std::string folder;
    if (const size_t at = text.find("\nfolder\t"); at != std::string::npos) folder = text.substr(at + 8, text.find('\n', at + 8) - (at + 8));
    Session st;
    if (!st.parse(text, folder)) return false;
    layout_applying_ = true;
    session_apply(st);
    layout_applying_ = false;
    const bool dock = text.find("\ndock\t1\n") != std::string::npos;
    drawer_close();
    if (dock && !dock_pane()) {
        if (dock_hidden()) {
            dock_show(pane_);
        } else if (Pane* const from = pane_) {  // (no terminal yet: a new one, the keyboard staying where it was)
            dock_terminal();
            focus_pane(from);
        }
    }
    else if (!dock && text.find("\ndock\t0\n") != std::string::npos && dock_pane()) dock_hide();
    place_panes(px_w_, px_h_);
    dirty_ = true;
    return true;
}

// The project folder's session, as things are now; written on the
// writer's thread (on quit, blit waits for it before it goes). The unsaved
// text first (snap_save), whatever becomes of the session.
void App::session_save(SaveWhy why) {
    SessionUi& u = *session_;
    bool scratch_kept = false;
    if (why == kSaveQuit) {
        scratch_kept = scratch().keep();  // (the scratch tabs, kept whatever the session does)
        for (Doc* d : open_docs()) undo_keep(*d);  // (and each saved file's undo history)
        terms_stay();
        kept_kernels().stay();
        const RemoteUntil soon(now_ns() + 2'000'000'000);  // (a machine that does not answer: its files are left there)
        for (Doc* d : open_docs()) {
            std::string there;  // (one not connected to is not waited for)
            if (!d->made_file.empty() && (!is_remote(d->made_file) || remote_for(d->made_file, &there))) fs_forget_made(d->made_file);
        }
    }
    terms_belong();
    if (u.dir.empty()) return;
    if (why != kSaveAway) snap_save(why, scratch_kept);
    if (u.folder.empty() || !cfg_.restore || throwaway_path(u.folder)) return;
    std::string text = session_text();
    std::string vim = cfg_.modal ? modal().state_text() : std::string();  // (with Vim off, the state a run with it kept is left as it is)
    const bool same = u.wrote.contains(u.folder) && u.wrote[u.folder] == text && (!cfg_.modal || (u.vim_wrote.contains(u.folder) && u.vim_wrote[u.folder] == vim));
    if (why == kSaveTimer && same) return;  // (nothing new since)
    u.tabs[u.folder] = header_tabs(text, u.folder);
    u.wrote[u.folder] = text;
    ++session_gen_;
    u.write(session_file(u.dir, u.folder), std::move(text));
    if (cfg_.modal) {
        u.vim_wrote[u.folder] = vim;
        u.write(vim_state_file(u.dir, u.folder), std::move(vim));
    }
}

// ---------------------------------------------------------------- unsaved snapshots

namespace {

// How long after a change the snapshots are written: 5 s, or BLIT_SNAPSHOT_MS (the tests').
u64 snap_every_ns() {
    static const u64 every = [] {
        const char* e = std::getenv("BLIT_SNAPSHOT_MS");
        return (e && *e ? static_cast<u64>(std::max(10, std::atoi(e))) : 5000ull) * 1'000'000ull;
    }();
    return every;
}

// A text on its way to its snapshot.
struct Taken {
    std::string name;
    std::vector<Piece> pieces;
    std::string own;             // (a text of no tab yet: the piece is of this)
    std::shared_ptr<void> held;  // (the editor waits for this before it lets the bytes go)
};

}  // namespace

// The unsaved snapshots: each tab with changes not saved (a new file's too,
// one here or nowhere yet, or on another machine: kept here), its text
// written again only when it has changed since. With the project folder's,
// or, in a window with none, with those of such windows; the scratch tabs
// (appscratch.cpp) with the latter in any window, until quitting keeps
// them its own way. A text's pieces are taken here (no copy of it: typing
// in a file of tens of MB does not stop at each), and written out on the
// writer's thread, the editor holding on to their bytes until they are. One
// over 64 MB is written once a minute at most; one over 1 GB is not kept.
//
// The texts first, then the list that names them, and only then are those
// no tab has now taken away, and what runs that ended had left: at any
// moment what is on disk is whole. So too when the folder changes: what
// was with the last one goes once it is with the next. One that could not
// be written (a full disk) is said, and tried again.
void App::snap_save(SaveWhy why, bool scratch_kept) {
    SessionUi& u = *session_;
    const std::string runs = u.dir + "/running";
    const std::string project = !u.folder.empty() && cfg_.restore && !throwaway_path(u.folder) ? snap_dir(u.dir, u.folder) : std::string();
    struct Now {
        std::string list;
        std::set<std::string> keep;
        std::vector<std::shared_ptr<Taken>> texts;
    };
    std::map<std::string, Now> all;
    std::map<u64, SessionUi::Kept> snaps;
    const u64 now = now_ns();
    bool later = false;  // (a large one's text not taken this time: the timer set again for it)
    // (Its file as this run's: the one it has, or a new one.)
    auto placed = [&](SessionUi::Kept& k, const std::string& dir) {
        if (k.name.empty() || k.dir != dir) k = {unsaved_run(runs) + "." + std::to_string(++u.snap_seq), dir, ~0ull, 0};
    };
    auto listed = [&](const SessionUi::Kept& k, UnsavedText t) {
        t.name = k.name;
        all[k.dir].keep.insert(k.name);
        all[k.dir].list += unsaved_line(t);
    };
    const bool discard = why == kSaveQuit && quit_discard_;
    for (Doc* d : open_docs()) {
        if (!d->ed.modified() || d->drawn_over() || d->nb || d->loading || (!d->title.empty() && d->given.empty())) continue;
        if (throwaway_path(d->ed.path)) continue;  // (its container goes with the window: nowhere to put it back)
        const bool is_scratch = scratch().kept(*d);
        if (is_scratch ? scratch_kept : discard || !cfg_.restore) continue;
        const std::string& dir = is_scratch || project.empty() ? u.loose : project;
        if (d->ed.buf.size() > (1ull << 30) || d->ed.path.find('\n') != std::string::npos) continue;
        SessionUi::Kept k;
        if (const auto was = u.snaps.find(d->id); was != u.snaps.end()) k = was->second;
        placed(k, dir);
        if (k.rev != d->ed.revision()) {
            if (why == kSaveTimer && d->ed.buf.size() > (64u << 20) && k.at_ns && now - k.at_ns < 60'000'000'000ull) {
                later = true;
            } else {
                auto t = std::make_shared<Taken>();
                t->name = k.name;
                d->ed.buf.snapshot(&t->pieces);
                t->held = d->ed.piece_readers.hold();
                all[dir].texts.push_back(std::move(t));
                k.rev = d->ed.revision(), k.at_ns = now;
            }
        }
        UnsavedText t;
        const u64 cur = std::min(d->ed.cursor(), d->ed.buf.size());
        t.line = d->ed.buf.line_of(cur), t.col = cur - d->ed.buf.line_start(t.line);
        t.path = !d->given.empty() ? d->given : d->ed.path.empty() ? std::string() : full_path(d->ed.path);
        // (Its file's time of change as it was: another machine's as its
        // agent last said it, asked again when it is opened; a script's
        // document: its saved text's hash.)
        t.stamp = t.path.empty() ? 0 : is_remote(t.path) || !d->given.empty() ? d->disk_stamp : file_stamp(t.path);
        listed(k, std::move(t));
        snaps[d->id] = std::move(k);
    }
    for (SessionUi::Waiting& w : u.waiting) {  // (another machine's, not come yet: kept as they were)
        if (discard && !w.asked_for) continue;
        placed(w.kept, project.empty() ? u.loose : project);
        if (w.kept.rev) {
            auto t = std::make_shared<Taken>();
            t->name = w.kept.name;
            t->own = w.text;
            all[w.kept.dir].texts.push_back(std::move(t));
            w.kept.rev = 0;
        }
        listed(w.kept, w.was);
    }
    // The texts of saves on their way to other machines, until they are
    // written: those of tabs closed since, and on quit any that no tab's
    // snapshot above has (they were asked to be saved, whatever became of
    // the other changes).
    std::map<u64, SessionUi::Kept> unwritten;
    for (const RemoteFiles::Unwritten& x : remote().unwritten(why == kSaveQuit)) {
        if (!x.text || snaps.contains(x.doc) || throwaway_path(x.path) || x.path.find('\n') != std::string::npos) continue;
        SessionUi::Kept k;
        if (const auto was = u.unwritten.find(x.id); was != u.unwritten.end()) k = was->second;
        placed(k, project.empty() ? u.loose : project);
        if (k.rev) {
            auto t = std::make_shared<Taken>();
            t->name = k.name;
            t->own = *x.text;
            all[k.dir].texts.push_back(std::move(t));
            k.rev = 0;
        }
        UnsavedText t;
        t.path = full_path(x.path), t.stamp = x.stamp;
        listed(k, std::move(t));
        unwritten[x.id] = std::move(k);
    }
    u.unwritten = std::move(unwritten);
    if (later && !snap_due_ns_) snap_due_ns_ = now + 60'000'000'000ull;
    u.snaps = std::move(snaps);
    // (Those to be looked over: until they have been, however blit ends.)
    std::map<u64, SessionUi::Kept> held;
    for (const RecoveryFeature::Held& h : recovery().held()) {
        SessionUi::Kept k;
        if (const auto was = u.held.find(h.id); was != u.held.end()) k = was->second;
        placed(k, project.empty() ? u.loose : project);
        if (k.rev) {
            auto t = std::make_shared<Taken>();
            t->name = k.name;
            t->own = *h.text;
            all[k.dir].texts.push_back(std::move(t));
            k.rev = 0;
        }
        listed(k, *h.was);
        held[h.id] = std::move(k);
    }
    u.held = std::move(held);
    // The folder's, then the windows' with none, then those left behind.
    std::vector<std::string> dirs;
    if (!project.empty()) dirs.push_back(project);
    dirs.push_back(u.loose);
    for (const auto& [dir, f] : u.snap_folders)
        if (std::ranges::find(dirs, dir) == dirs.end()) dirs.push_back(dir);
    for (const std::string& dir : dirs) {
        Now& n = all[dir];
        SessionUi::SnapFolder& f = u.snap_folders[dir];
        std::vector<std::string> was_kept = dir == u.loose ? scratch().taken_files() : std::vector<std::string>();
        if (n.texts.empty() && f.taken.empty() && was_kept.empty() && (f.written ? f.list == n.list : n.list.empty())) {
            if (n.list.empty()) u.snap_folders.erase(dir);
            continue;
        }
        f.list = n.list;
        f.written = true;
        u.run([this, handle = main_.handle(), dir, runs, n = std::move(n), taken = std::exchange(f.taken, {}), was_kept = std::move(was_kept)] {
            std::string err;
            std::set<std::string> failed;
            for (const std::shared_ptr<Taken>& t : n.texts) {
                if (!t->own.empty()) t->pieces = {Piece{t->own.data(), static_cast<u32>(t->own.size()), 0}};
                if (!unsaved_write(dir, t->name, t->pieces, &err)) failed.insert(t->name);
                t->held.reset();  // (done with the editor's bytes)
            }
            const bool ok = unsaved_list_write(dir, unsaved_run(runs), n.list, &err) && failed.empty();
            if (ok) {
                unsaved_clean(dir, runs, n.keep, taken);
                for (const std::string& file : was_kept) std::remove(file.c_str());  // (what the last quit kept: with these now)
            }
            handle.post([this, dir, failed, ok, taken, was_kept, err] {
                if (!ok && !was_kept.empty()) scratch().take_back(was_kept);
                snap_written(dir, failed, ok, taken, err);
            });
        });
    }
}

// How a folder's snapshots went (main thread). Not written: told once, and
// tried again in a while, the texts that could not be with them.
void App::snap_written(const std::string& dir, const std::set<std::string>& failed, bool ok, const std::set<std::string>& taken, const std::string& err) {
    SessionUi& u = *session_;
    if (ok) {
        u.snap_failed = false;
        return;
    }
    for (auto& [doc, k] : u.snaps)
        if (failed.contains(k.name)) k.rev = ~0ull, k.at_ns = 0;
    for (SessionUi::Waiting& w : u.waiting)
        if (failed.contains(w.kept.name)) w.kept.rev = ~0ull;
    for (auto& [item, k] : u.held)
        if (failed.contains(k.name)) k.rev = ~0ull;
    for (auto& [save, k] : u.unwritten)
        if (failed.contains(k.name)) k.rev = ~0ull;
    SessionUi::SnapFolder& f = u.snap_folders[dir];
    f.written = false;
    f.taken.insert(taken.begin(), taken.end());
    if (!snap_due_ns_) snap_due_ns_ = now_ns() + snap_every_ns() * 3;
    if (!std::exchange(u.snap_failed, true)) notify("The text not saved yet could not be kept for a crash: " + err + ". Save it, or make room; blit tries again", 2);
}

void App::snap_note() {
    if (!snap_due_ns_ && !session_->dir.empty() && (cfg_.restore || cfg_.keep_scratch)) snap_due_ns_ = now_ns() + snap_every_ns();
}

void App::snap_soon() {
    snap_due_ns_ = 0;
    snap_note();
}

bool App::snap_settled() const { return !snap_due_ns_ && session_->idle(); }

int App::snap_wait_ms() const {
    if (!snap_due_ns_) return -1;
    const u64 now = now_ns();
    return snap_due_ns_ <= now ? 0 : static_cast<int>((snap_due_ns_ - now) / 1'000'000 + 1);
}

void App::snap_tick() {
    if (!snap_due_ns_ || now_ns() < snap_due_ns_) return;
    snap_due_ns_ = 0;
    session_save(kSaveTimer);
}

// The snapshots runs that ended left in a folder of them, after the
// project folder's tabs have come back: a file's text put back in its tab
// (one edit: undo goes back to what is on disk), unless the file has
// changed since, or its tab has changes of its own, when the text waits in
// the review of recovered text (apprecovery.hpp), which then comes up; a
// new file's in a new tab. `named`: those a
// session of an older blit's names. What they left goes once this run has
// kept the texts itself (snap_save).
void App::snap_restore(const std::string& folder, const std::vector<UnsavedText>& named) {
    SessionUi& u = *session_;
    std::set<std::string> files;
    std::vector<UnsavedText> left = unsaved_left(folder, u.dir + "/running", named, &files);
    std::vector<std::string> texts(left.size());
    std::string why;
    for (size_t i = 0; i < left.size(); ++i)
        if (!fs_read_whole(folder + "/" + left[i].name, &texts[i], &why, 1ull << 30, {})) left[i].name.clear();
    if (!why.empty()) {  // (one that cannot be read: nothing of theirs taken away, so that the next start tries again)
        files.clear();
        notify("Text kept from before blit ended could not be read: " + why + ". It is still in " + folder, 2);
    }
    if (!files.empty()) u.snap_folders[folder].taken.insert(files.begin(), files.end()), snap_soon();
    if (left.empty()) return;
    for (size_t i = 0; i < left.size(); ++i) {
        const UnsavedText& s = left[i];
        if (s.name.empty()) continue;
        const std::string& text = texts[i];
        Doc* d = nullptr;
        if ((is_remote(s.path) || script_address(s.path)) && s.stamp != 0) {
            // (Its file comes from its machine on a thread, or a script gives it: the text put
            // back once it has, if it has not changed there since.)
            u.waiting.push_back({s, text, {}});
            Pane* where = nullptr;
            size_t index = 0;
            if (!find_open(s.path, &where, &index)) open_path(s.path.c_str());
            else if (Doc* there = where->docs[index].get(); !there->loading) snap_remote_opened(*there);
            continue;
        }
        // (One written by an older blit on a Mac has whole seconds.)
        constexpr i64 kSecond = 1'000'000'000;
        const i64 now = file_stamp(s.path);
        const bool same = !s.path.empty() && (now == s.stamp || (s.stamp && s.stamp % kSecond == 0 && now / kSecond == s.stamp / kSecond));
        if (!s.path.empty()) d = recovery().tab_of(s.path, true);
        if (d) {
            Pane* where = nullptr;
            size_t index = 0;
            if (find_doc(d->id, &where, &index)) focus_pane(where), tab_show(index);
            if (!snap_put_back(*d, s, text, same, d->ed.modified() ? "its tab has other changes: not in it yet" : "changed on disk since: not in its tab yet")) continue;
        } else {
            // (The empty tab blit starts with takes the first.)
            const Doc& front = *pane_->doc;
            if (!front.ed.path.empty() || !front.title.empty() || front.ed.buf.size() || front.ed.modified() || front.term || front.read_only || front.hex) tab_new();
            d = pane_->doc;
            d->ed.insert(text);
            if (!s.path.empty()) notify(std::string(base_name(s.path)) + " cannot be changed here: the changes blit kept for it are in a new tab", 1);
        }
        Editor& ed = d->ed;
        const u64 last = ed.buf.line_count() ? ed.buf.line_count() - 1 : 0, line = std::min(s.line, last), start = ed.buf.line_start(line);
        ed.move_to(std::min(start + s.col, ed.line_end(line)), false);
    }
    scroll_to_cursor(true);
    recovery().appear(true);  // (what of it is not as on disk, to look over)
    dirty_ = true;
}

// A kept text put back in its file's tab as one edit, where the file is as
// it was (`same`) and the tab has no changes of its own; else kept by the
// review of recovered text, which has it differ from the tab (`why`). One
// that is what the tab has already is no news. True: it is in the tab.
bool App::snap_put_back(Doc& d, const UnsavedText& was, const std::string& text, bool same, const char* why) {
    std::string now = d.ed.buf.text(0, d.ed.buf.size());
    if (now == text) return false;
    if (!same || d.ed.modified()) return recovery().hold(d, was, text, why), false;
    d.ed.begin_group();
    d.ed.replace(0, d.ed.buf.size(), text);
    d.ed.end_group();
    recovery().put_back(d, was, std::move(now));
    return true;
}

// As blit starts: what a crash left of windows with no folder, and of the
// scratch tabs. The file blit was started with stays in front.
void App::snap_restore_loose() {
    SessionUi& u = *session_;
    if (u.loose.empty()) return;
    const u64 front = pane_->doc->ed.path.empty() ? 0 : pane_->doc->id;
    snap_restore(u.loose, {});
    Pane* where = nullptr;
    size_t at = 0;
    if (!front || pane_->doc->id == front || !find_doc(front, &where, &at)) return;
    focus_pane(where);
    tab_show(at);
}

// A file from another machine in its tab: the snapshot of its unsaved
// changes put back, if one waits for it and the file there is as it was;
// else kept for the review of recovered text. Either way that is said. (Two
// can wait for one file: a text still to be looked over, and a later one.
// The one that can go in the tab goes first.)
void App::snap_remote_opened(Doc& d) {
    if (!session_) return;
    SessionUi& u = *session_;
    const std::string path = d.given.empty() ? full_path(d.ed.path) : d.given;
    std::vector<SessionUi::Waiting> mine;
    std::erase_if(u.waiting, [&](SessionUi::Waiting& w) {
        if (w.was.path != path) return false;
        mine.insert(w.was.stamp == d.disk_stamp ? std::ranges::find_if(mine, [&](const SessionUi::Waiting& o) { return o.was.stamp != d.disk_stamp; }) : mine.end(), std::move(w));
        return true;
    });
    if (mine.empty()) return;
    bool asked_for = true;
    for (const SessionUi::Waiting& w : mine) {
        asked_for &= w.asked_for;
        if (d.read_only || (d.nb && !NotebookFeature::script(d))) {  // (a notebook's tab holds its cells, not its file's text)
            tab_new();
            pane_->doc->ed.insert(w.text);
            notify(std::string(base_name(w.was.path)) + " cannot be changed here: the changes blit kept for it are in a new tab", 1);
        } else if (snap_put_back(d, w.was, w.text, d.disk_stamp == w.was.stamp, d.ed.modified() ? "its tab has other changes: not in it yet" : d.given.empty() ? "changed on its machine since: not in its tab yet" : "changed since: not in its tab yet")) {
            Editor& ed = d.ed;
            const u64 last = ed.buf.line_count() ? ed.buf.line_count() - 1 : 0, line = std::min(w.was.line, last), start = ed.buf.line_start(line);
            ed.move_to(std::min(start + w.was.col, ed.line_end(line)), false);
        }
    }
    if (!asked_for || !recovery().held().empty()) recovery().appear(false);  // (a save not made just now has been said, and its text is in its tab)
    snap_note();  // (written again as this window's)
    dirty_ = true;
}

void App::snap_remote_refused(const std::string& path) {
    if (!session_) return;
    SessionUi& u = *session_;
    const auto it = std::ranges::find_if(u.waiting, [&](const SessionUi::Waiting& w) { return w.was.path == full_path(path); });
    if (it == u.waiting.end()) return;
    const SessionUi::Waiting w = std::move(*it);
    u.waiting.erase(it);
    tab_new();
    pane_->doc->ed.insert(w.text);
    notify(std::string(base_name(path)) + " cannot be opened: the changes blit kept for it are in a new tab", 1);
    snap_note();
    dirty_ = true;
}

// (The tab typed into meanwhile keeps the keyboard.)
void App::snap_unwritten(const std::string& path, std::string text, i64 stamp) {
    SessionUi& u = *session_;
    UnsavedText was;
    was.path = full_path(path), was.stamp = stamp;
    std::erase_if(u.waiting, [&](const SessionUi::Waiting& w) { return w.asked_for && w.was.path == was.path; });  // (an earlier save's)
    u.waiting.push_back({std::move(was), std::move(text), {}, true});
    snap_soon();
    Pane* where = nullptr;
    size_t at = 0;
    if (find_open(path, &where, &at)) {
        if (Doc* d = where->docs[at].get(); !d->loading) snap_remote_opened(*d);
        return;
    }
    const u64 front = pane_->doc->id;
    open_path(path.c_str());
    if (pane_->doc->id != front && find_doc(front, &where, &at)) {
        focus_pane(where);
        tab_show(at);
    }
}

std::string App::session_dump() {
    SessionUi& u = *session_;
    if (u.folder.empty()) return "no project folder";
    return session_text();
}

// ---------------------------------------------------------------- bringing back

namespace {

// A tab that cannot simply go when another arrangement takes the window's
// place: changes not saved, a program still running, a profile (made, not read).
bool must_stay(const Doc& d) {
    if (d.ed.modified() || d.prof) return true;
    return d.term && !d.term_closed;
}

}  // namespace

// The tabs of files in the folder left (and not in the one come to) closed,
// but those that must stay.
void App::session_leave(const std::string& was, const std::string& now) {
    std::vector<u64> go;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            const std::string full = d->ed.path.empty() || !d->title.empty() ? std::string() : full_path(d->ed.path);
            if (full.empty() || must_stay(*d) || !full.starts_with(was + "/") || full.starts_with(now + "/")) continue;
            if (std::ranges::find(go, d->id) == go.end()) go.push_back(d->id);
        }
    Pane* const keep = pane_;
    for (const u64 id : go) {
        Pane* p = nullptr;
        size_t i = 0;
        while (find_doc(id, &p, &i)) {  // (each split that shows it)
            pane_ = p;
            if (!tab_close(i, true)) break;
        }
    }
    pane_ = std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& q) { return q.get() == keep; }) ? keep : panes_.empty() ? nullptr : panes_.front().get();
    layout_closed_aside();
    dirty_ = true;
}

// The window as the session has it. A tab already open that the session
// has is taken as it is (its changes, its undo, its view); one that must
// stay (see must_stay) goes to the split that gets the keyboard; the rest
// are closed. A file here is read now; one on another machine gets its tab
// now and its text when the connection is up (as any file there does).
void App::session_apply(Session& st) {
    SessionUi& u = *session_;
    if (!layout_applying_) layout_steps_forget();  // (another arrangement altogether, not a step from this one)
    std::set<std::string> seen;
    const size_t files = Session::prune(st.root, seen);
    if (files > 0) {
        drawer_close();
        windows_fold();  // (other windows' tabs back in the first window, which the session then arranges: appwindows.cpp)
        lsp().stop_lsp();
        lsp().lsp_close(LspFeature::kPopAll);
        drag_cancel();
        // The terminals' split along the bottom is put away whole while the
        // arrangement changes (its programs keep running), and back after.
        // (One with no terminal left in it is only a split like any other.)
        const Pane* dock = dock_pane();
        const bool docked = dock && std::ranges::any_of(dock->docs, [](const std::shared_ptr<Doc>& d) { return d->term != nullptr; });
        if (docked) dock_hide();
        // What there is now: the session's files, what must stay, the rest.
        std::map<std::string, std::shared_ptr<Doc>> have;
        std::vector<std::shared_ptr<Doc>> stay;
        std::vector<const Doc*> gone;  // (let go of: once, however many splits showed it)
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->doc) p->doc->scroll_x = p->target_x, p->doc->scroll_y = p->target_y;  // (its view goes with it)
            for (std::shared_ptr<Doc>& d : p->docs) {
                const std::string full = !d->given.empty() ? d->given : d->ed.path.empty() || !d->title.empty() ? std::string() : full_path(d->ed.path);
                if (!full.empty() && seen.contains(full) && !have.contains(full)) have[full] = std::move(d);
                else if (const auto same = have.find(full); !full.empty() && same != have.end() && same->second.get() == d.get()) d.reset();  // (shown in two splits: one document)
                else if (std::ranges::any_of(stay, [&](const std::shared_ptr<Doc>& x) { return x.get() == d.get(); })) d.reset();
                else if (must_stay(*d) || layout_applying_) stay.push_back(std::move(d));  // (a layout leaves the files it does not have open, with the keyboard's split)
                else if (std::ranges::find(gone, d.get()) == gone.end()) gone.push_back(d.get()), forget_doc(d.get());
            }
            p->docs.clear();
            p->doc = nullptr;
        }
        if (!layout_applying_) layout_closed_aside();
        panes_.clear();
        split_.reset();
        pane_ = nullptr;

        auto ch_of = [&](const Pane* p) { return static_cast<double>(pane_font(*p).cell_h()); };  // (each split's cells: a zoomed one's are its own)
        std::set<u64> placeholders;
        std::map<Pane*, Doc*> fronts;
        std::vector<std::tuple<Pane*, u64, double>> tops;  // (each view's top line, made rows once the splits are placed)
        Pane* focused = nullptr;
        restoring_ = true;
        auto build = [&](auto&& self, const Session::Node& n) -> std::unique_ptr<SplitNode> {
            auto out = std::make_unique<SplitNode>();
            if (!n.leaf) {
                out->side_by_side = n.side_by_side;
                out->share = n.share;
                out->a = self(self, *n.a);
                out->b = self(self, *n.b);
                return out;
            }
            Pane* p = add_pane();
            out->pane = p;
            pane_ = p;
            if (n.focused || !focused) focused = p;
            p->doc = add_doc(0);  // (open_path wants a tab in front: the first file read takes this one's place)
            p->tab = 0;
            p->lock = n.lock;
            if (n.zoom) pane_zoom(*p, n.zoom);  // (its own text size, before its views are placed in its cells)
            placeholders.insert(p->doc->id);
            for (size_t i = 0; i < n.files.size(); ++i) {
                const Session::File& f = n.files[i];
                if (const auto it = have.find(f.path); it != have.end()) {  // open already: as it is
                    p->docs.push_back(std::move(it->second));
                    have.erase(it);
                    tab_show(p->docs.size() - 1);
                } else {
                    tab_show(p->docs.size() - 1);  // (a file opened goes after the one in front: the last)
                    if (!open_path(f.path.c_str()) || p->doc->address().empty()) continue;
                    Doc& d = *p->doc;
                    if (d.loading) {  // another machine's: where it goes, once it is here
                        d.goto_line = f.line;
                        d.goto_col = f.col;
                        d.goto_utf16 = false;
                        u.views[d.id] = {f.top, f.left};
                    } else if (!d.image && !d.pdf && !d.table && !d.pcap) {
                        Editor& ed = d.ed;
                        const u64 last = ed.buf.line_count() > 0 ? ed.buf.line_count() - 1 : 0, line = std::min(f.line, last);
                        const u64 start = ed.buf.line_start(line);
                        u64 off = std::min(start + f.col, ed.line_end(line));
                        for (char c; off > start && ed.buf.read(off, &c, 1) == 1 && (static_cast<unsigned char>(c) & 0xC0) == 0x80;) --off;  // (not inside a character)
                        ed.move_to(off, false);
                        p->scroll_y = p->target_y = std::min(f.top, static_cast<double>(last)) * ch_of(p);
                        tops.emplace_back(p, d.id, f.top);
                        p->scroll_x = p->target_x = f.left * pane_font(*p).cell_w();
                        p->cache_rev = ~0ull;
                    }
                }
                if (i == n.front || !fronts.contains(p)) fronts[p] = p->doc;
            }
            return out;
        };
        split_ = build(build, *st.root);
        restoring_ = false;
        if (!focused) focused = panes_.front().get();
        // What must stay, in the split with the keyboard; and the empty tabs
        // the splits were begun with go where there is anything else.
        pane_ = focused;
        for (std::shared_ptr<Doc>& d : stay) {
            focused->docs.push_back(std::move(d));
            tab_show(focused->docs.size() - 1);
        }
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->docs.size() > 1 && placeholders.contains(p->docs.front()->id)) {
                if (p->doc == p->docs.front().get()) p->doc = nullptr;
                p->docs.erase(p->docs.begin());
            }
            pane_ = p.get();
            Doc* front = fronts.contains(p.get()) ? fronts[p.get()] : nullptr;
            size_t at = p->docs.size() - 1;
            for (size_t k = 0; k < p->docs.size(); ++k)
                if (p->docs[k].get() == front) at = k;
            if (!p->doc) {  // (the one in front went: another, without keeping a view for the one gone)
                p->doc = p->docs[at].get();
                p->tab = at;
                p->scroll_x = p->target_x = p->doc->scroll_x;
                p->scroll_y = p->target_y = p->doc->scroll_y;
            }
            for (size_t k = 0; k < p->docs.size(); ++k)
                if (p->docs[k].get() == p->doc) p->tab = k;
            tab_show(at);
        }
        pane_ = focused;
        if (docked) dock_show(focused);
        pane_ = focused;
        place_panes(px_w_, px_h_);
        // Each view's top was kept as a line: the rows to it are this
        // window's (a file that wraps, at its split's width now).
        for (const auto& [p, id, top] : tops) {
            const auto it = std::ranges::find_if(p->docs, [&](const std::shared_ptr<Doc>& x) { return x->id == id; });
            if (it == p->docs.end()) continue;
            Doc& d = **it;
            pane_ = p;
            if (&d == p->doc) {
                wrap_sync(*p);
                p->scroll_y = p->target_y = view_rows(*p, d, top) * ch_of(p);
            } else if (const auto at = p->places.find(id); at != p->places.end() && at->second.scrolled) {
                at->second.scroll_y = view_rows(*p, d, top) * ch_of(p);
            } else {
                d.scroll_y = view_rows(*p, d, top) * ch_of(p);
            }
        }
        pane_ = focused;
        for_each_pane([this] {  // (a file that has grown shorter: its view within it)
            pane_->target_y = pane_->scroll_y = std::clamp(pane_->target_y, 0.0, std::max(0.0, max_scroll_y()));
        });
        // The languages chosen for files: their colours start again in them
        // (one on its way from another machine starts with it when it is here).
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) {
                const auto it = d->address().empty() ? st.langs.end() : st.langs.find(d->given.empty() ? full_path(d->ed.path) : d->given);
                if (it == st.langs.end() || d->lang == it->second) continue;
                if (d->loading) d->lang = it->second;
                else set_language(*d, it->second);
            }
        lsp_pending_ = grammars_pending_ = true;
        vim_attach();
        // (A notebook in front of a split: its view beside it, as opening one shows it.)
        std::vector<Pane*> notebooks;
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->doc && p->doc->nb && !p->floating && p.get() != dock_pane()) notebooks.push_back(p.get());
        for (Pane* p : notebooks) {
            pane_ = p;
            markdown().open();
        }
        if (!notebooks.empty()) {
            pane_ = notebooks.back();
            focus_pane(focused);
        }
    }
    // Each file's folds, as they were closed (a file on its way from another machine: none).
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (const auto it = d->ed.path.empty() || d->loading ? st.folds.end() : st.folds.find(full_path(d->ed.path)); it != st.folds.end() && d->folds.empty())
                fold_restore(*d, it->second);
    for (auto& [config, list] : st.run_args) run_args_.try_emplace(config, std::move(list));
    for (const auto& [from, to] : st.paths)
        if (std::ranges::none_of(path_learned_, [&](const auto& m) { return m.first == from; })) path_learned_.emplace_back(from, to), path_chosen_.insert(from);
    // The terminals, each in the folder its shell was in, in the split along
    // the bottom (the keyboard staying where it is); not when the window has
    // shells running already (brought from the folder before).
    if (!layout_applying_ || !st.terms.empty()) {
        bool shells = false;
        for (Doc* d : terms().all()) shells |= !TermTabs::keep(*d->term) && !TermTabs::stream(*d->term) && !TermTabs::follow(*d->term) && !TermTabs::ended(*d->term);
        term_restore(st.terms, layout_applying_ ? nullptr : &st.term_ids, st.term_names, !shells);
    }
    if (st.panel) panel_session_set(st.panel_open, st.panel_tab, st.panel_cols);
    if (!layout_applying_ && !st.roots.empty() && !opt_.notes) panel_extras_set(st.roots);  // (the folder's others, beside it; the Notes window's: NotesFeature::folders_check)
    if (!layout_applying_) {  // (a layout is the arrangement alone: the rest of the session stays as it is)
        if (!st.build.empty()) builds().build_choose(st.build);
        problems_keep(st.problems);
        debug().session_take(st.debug);
        python().session_take(st.python);
        pins_ = std::move(st.pins);
        for (auto& [path, use] : st.uses) uses_.try_emplace(path, use);  // (what this window has counted since is newer)
        forwards().reach_again(st.folder, st.forwards);
        u.tabs[st.folder] = static_cast<int>(files);
    }
    ref_restore(st.ref);  // (the reference slot, beside the splits)
    ++session_gen_;
    place_panes(px_w_, px_h_);
    pick_theme();
    dirty_ = true;
}

// Another working tree of the repository opened as the folder worked in,
// from the tree `from`: its session, if it has one. Else it starts with
// the tabs the window has, each file of `from` at its place in this tree
// (those it has), and the rest go as for another folder's session; none
// of `from`'s files is left in front under this tree's name.
void App::worktree_open(const std::string& path, const std::string& from) {
    SessionUi& u = *session_;
    const std::string dir = folder_key(path), old = folder_key(from), was = u.folder;
    if (dir.empty() || old.empty() || dir == old || dir == was) return (void)project_open(path);
    // Where in `from` a file is (from its slash on), or nothing. Git names
    // the tree by its real path; the tabs keep the path they were opened
    // by, which may go through a link (/tmp, a linked project folder).
    char buf[PATH_MAX];
    const std::string real_old = !is_remote(old) && ::realpath(old.c_str(), buf) ? std::string(buf) : old;
    auto in_old = [&](const std::string& file) -> std::string {
        if (file.starts_with(old + "/")) return file.substr(old.size());
        if (const std::string real = real_place(file); real.starts_with(real_old + "/")) return real.substr(real_old.size());
        return {};
    };
    const std::string text = session_text();  // (as the window is, before the folder changes)
    if (project_open(dir)) return;
    Session st;
    if (!st.parse(text, was)) return;
    auto move = [&](auto&& self, Session::Node* n) -> void {
        if (!n) return;
        self(self, n->a.get());
        self(self, n->b.get());
        for (Session::File& f : n->files)
            if (const std::string rest = in_old(f.path); !rest.empty()) f.path = dir + rest;
    };
    move(move, st.root.get());
    for (std::string& pin : st.pins)
        if (const std::string rest = in_old(pin); !rest.empty()) pin = dir + rest;
    st.uses.clear();  // (the other tree's)
    st.folder = dir;
    st.panel = false;  // (the side panel as it is, and the Build tab's task is the other tree's)
    st.build.clear();
    std::set<std::string> seen;
    if (Session::prune(st.root, seen) > 0) return session_apply(st);
    // (None of them is in this tree: the other tree's go all the same.)
    std::vector<u64> theirs;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (!d->ed.path.empty() && d->title.empty() && !in_old(full_path(d->ed.path)).empty() && !must_stay(*d)) theirs.push_back(d->id);
    Pane* const focused = pane_;
    for (const u64 id : theirs) {
        Pane* where = nullptr;
        size_t at = 0;
        while (find_doc(id, &where, &at)) {  // (each split that shows it)
            pane_ = where;
            tab_close(at, true);
        }
    }
    if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == focused; })) pane_ = focused;
    dirty_ = true;
}

// A file from another machine that a session opened is here: its view as
// the session had it (the cursor went where it was: goto_line).
bool App::session_arrived(Pane& p, Doc& d) {
    SessionUi& u = *session_;
    const auto v = u.views.find(d.id);
    if (v == u.views.end()) return false;
    const double ch = pane_font(p).cell_h(), cw = pane_font(p).cell_w();
    if (&d == p.doc) wrap_sync(p);  // (its rows: the line kept is turned into them)
    const double top = view_rows(p, d, v->second.first) * ch, left = v->second.second * cw;
    u.views.erase(v);
    if (&d == p.doc) {
        p.scroll_y = p.target_y = top;
        p.scroll_x = p.target_x = left;
        p.cache_rev = ~0ull;
    } else {
        d.scroll_y = top;
        d.scroll_x = left;
    }
    dirty_ = true;
    return true;
}

// One that could not be read: if a session opened it, it goes without a
// word if it is no longer there, and with one (once for the same reason)
// if it could not be read for another.
bool App::session_dropped(u64 doc, const std::string& why) {
    SessionUi& u = *session_;
    if (!u.views.erase(doc)) return false;
    if (!why.empty() && why != u.dropped_why) {
        u.dropped_why = why;
        notify(why, 1);
    }
    return true;
}

// ---------------------------------------------------------------- trusting a folder

namespace {

constexpr const char* kGitHooks = "its git hooks";
constexpr const char* kGitPrograms = "programs its .git/config names";

// Whose Python a folder would run once trusted, as the project's Python is
// looked for (apppython.cpp's kFind, in its order): its own environment's,
// or the one that its pixi, Poetry, Hatch or uv files say. "" for none.
std::string python_of(const std::string& dir) {
    auto is_file = [&](const std::string& rel) { return fs_kind(path_join(dir, rel)) == 1; };
    for (const char* v : {".venv", "venv"})
        if (is_file(std::string(v) + "/bin/python")) return v;
    std::string project;
    (void)fs_read(path_join(dir, "pyproject.toml"), &project, 1u << 20);
    auto says = [&](std::string_view what) { return project.find(what) != std::string::npos; };
    if ((is_file("pixi.toml") || says("[tool.pixi")) && is_file(".pixi/envs/default/bin/python")) return "pixi";
    if (is_file("poetry.lock") || says("[tool.poetry")) return "Poetry";
    if (is_file("hatch.toml") || says("[tool.hatch.envs")) return "Hatch";
    if (is_file("uv.lock") || says("uv_build") || says("[tool.uv")) return "uv";
    return {};
}

// What of a folder's own waits for it to be trusted (trust.hpp), what it
// has of it, as the message says it. Any thread: a folder on another
// machine is looked at there.
std::vector<std::string> held_files(const std::string& dir) {
    std::vector<std::string> out;
    const bool here = !is_remote(dir);
    auto is_file = [&](const std::string& rel) { return fs_kind(dir + "/" + rel) == 1; };
    for (const char* f : {".blit/init.lua", ".blit/local.lua", ".blit/env", ".blit/run.json", ".blit/tasks.json"})
        if ((here || (std::string_view(f) != ".blit/init.lua" && std::string_view(f) != ".blit/local.lua")) && is_file(f)) out.emplace_back(f);
    for (const char* f : {".blit/sim.json", ".blit/cosim.json", ".blit/hostlogic.json"})  // (run on this machine alone)
        if (here && is_file(f)) out.emplace_back(f);
    if (fs_kind(dir + "/.blit/translators") == 2) out.emplace_back(".blit/translators");
    if (fs_kind(dir + "/.blit/instruments") == 2) out.emplace_back(".blit/instruments");
    if (is_file(".vscode/tasks.json") || is_file(".vscode/launch.json")) out.emplace_back(".vscode's tasks");
    if (const std::string of = python_of(dir); !of.empty()) out.push_back(of + "'s Python");
    for (const char* f : {".gdbinit", ".lldbinit"})
        if (is_file(f)) out.emplace_back(f);
    // (What Bazel runs to answer anything of a workspace; what a Spack environment's packages are made by.)
    for (const char* f : {"MODULE.bazel", "WORKSPACE.bazel", "WORKSPACE", "spack.yaml"})
        if (is_file(f)) out.emplace_back(f);
    if (here && is_file(".env")) out.emplace_back(".env");  // (a terminal's variables: TermsFeature::env)
    // (Its git's: hooks it would run, and programs its own settings name.)
    if (const std::string top = folder_work_tree(dir); here && !top.empty()) {
        bool hooks = false;
        std::string own, common;  // (a linked worktree's .git is a file that names them)
        if (!git_dirs(top, &own, &common)) return out;
        for (const FsEntry& e : fs_list(common + "/hooks", FsLinks::kWorking)) hooks |= !e.dir && !e.name.ends_with(".sample");
        bool runs = false;
        for (const std::string& file : {common + "/config", own + "/config.worktree"}) {
            std::string config;
            if (!fs_read(file, &config, 1u << 20)) continue;
            for (char& c : config) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const char* k : {"fsmonitor", "hookspath", "pager", "sshcommand", "askpass", "helper", "textconv", "external", "driver", "clean", "smudge", "process", "program",
                                  "uploadpack", "receivepack", "editor", "gitproxy"})
                runs |= config.find(k) != std::string::npos;
        }
        if (hooks) out.emplace_back(kGitHooks);
        if (runs) out.emplace_back(kGitPrograms);
    }
    return out;
}

std::string listed(const std::vector<std::string>& files) {
    std::string list;
    for (size_t i = 0; i < files.size(); ++i) list += (i == 0 ? "" : i + 1 == files.size() ? " and " : ", ") + files[i];
    return list;
}

// The start of a file, for the box that asks: what it would run.
std::string file_head(const std::string& path) {
    std::string text;
    if (!fs_read(path, &text, 4097)) return {};
    bool cut = text.size() > 4096;
    if (cut) text.resize(4096);
    std::string out;
    int lines = 0;
    for (size_t at = 0; at < text.size() && lines < 12; ++lines) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        out += "    " + text.substr(at, std::min<size_t>(nl - at, 100)) + (nl - at > 100 ? "\xE2\x80\xA6\n" : "\n");
        at = nl + 1;
        if (lines == 11 && at < text.size()) cut = true;
    }
    if (cut) out += "    \xE2\x80\xA6\n";  // (there is more of it, said)
    return out;
}

}  // namespace

// What waits for a folder to be trusted, looked at once for the message and
// the box: its own files, and those of the .blit folder of the work tree it
// is in, which is what is trusted (trust_top). Any thread.
struct App::TrustAsk {
    std::string dir, top;
    bool held = false;               // (not trusted; else it is, and `files` are scripts not as they were approved)
    bool known = false;              // (not held: one of `files` was approved, and has changed since; else none was yet)
    std::vector<std::string> files;  // as the message and the box list them (the work tree's by their whole paths)
    struct Script {
        std::string named, dir, head;  // as listed, the folder it is of, and what it starts with
        FolderScripts seen;            // (its hash as it was read for the box: that is what Trust approves)
    };
    std::vector<Script> scripts;
};

App::TrustAsk App::trust_look(const std::string& dir) {
    TrustAsk a;
    a.dir = trust_key(dir);
    a.top = trust_top(dir);
    a.held = folder_held_back(dir);
    auto script = [&](const std::string& of, const std::string& rel, const std::string& named) {
        FolderScripts now = folder_scripts(of);
        const auto it = now.find(rel);
        if (it == now.end()) return;
        a.scripts.push_back({named, of, file_head(of + "/" + rel), {{rel, it->second}}});
    };
    if (!a.held) {
        a.files = folder_scripts_waiting(a.dir);
        for (const std::string& f : a.files) script(a.dir, f, f), a.known |= folder_script_known(a.dir, f);
        return a;
    }
    a.files = held_files(a.dir);
    for (const auto& [rel, hash] : folder_scripts(a.dir)) script(a.dir, rel, rel);
    if (a.top == a.dir) return a;
    for (const std::string& f : held_files(a.top))
        if (f != kGitHooks && f != kGitPrograms) a.files.push_back(a.top + "/" + f);  // (its git's were said with the folder's)
    for (const auto& [rel, hash] : folder_scripts(a.top)) script(a.top, rel, a.top + "/" + rel);
    return a;
}

// Once a folder is the one worked in: one not trusted (or with .blit files
// not approved as they are) that has something of its own that waits is
// offered, in a message (nothing waits on it). A folder on another machine
// is looked at there first, on a thread. (again: whatever was asked before.)
void App::trust_check(const std::string& dir, bool again) {
    if (dir.empty()) return;
    const std::string top = trust_top(dir);
    if (!again && folder_trust_asked(top)) return;
    folder_trust_later(top);  // (asked once, whatever is found)
    if (!is_remote(dir)) return trust_offer(trust_look(dir));
    copy_thread([this, dir](std::stop_token) {
        main_.post([this, dir, a = std::make_shared<TrustAsk>(trust_look(dir))] {
            if (const std::string* root = panel_root(); root && *root == dir) trust_offer(*a);
        });
    });
}

// Asked once a run, in a message with a button that opens a box saying what
// would run, with Trust and Not now: nothing is trusted by a click on the
// message itself. Letting it go is "not now".
void App::trust_offer(const TrustAsk& a) {
    if (a.files.empty()) return;
    const bool one = a.files.size() == 1;
    const std::string text = a.held ? a.top + " is not trusted, so blit runs none of its own files: " + listed(a.files) +
                                          ". Trust\xE2\x80\xA6 shows them, with Trust and Not now (\"Trust this folder\" in the command search asks again)."
                                    : a.dir + "/" + listed(a.files) + (one ? " is" : " are") +
                                          (a.known ? " new or changed since you trusted the folder, so " : " not approved yet (the folder is trusted, but each script of it is approved by itself), so ") + (one ? "it waits. Trust\xE2\x80\xA6 shows it" : "they wait. Trust\xE2\x80\xA6 shows them") +
                                          ", with Trust and Not now.";
    notify_act(text, kWarn, "Trust\xE2\x80\xA6", [this, dir = a.dir] { trust_show(dir); });
}

// The box, with the folder's files as they are now (on another machine:
// read there first, on a thread).
void App::trust_show(const std::string& dir) {
    if (!is_remote(dir)) return trust_ask(trust_look(dir));
    copy_thread([this, dir](std::stop_token) {
        main_.post([this, a = std::make_shared<TrustAsk>(trust_look(dir))] { trust_ask(*a); });
    });
}

// What trusting the folder would let run, the start of each of its scripts
// shown; Trust or Not now. What is approved is what was shown: a script
// changed while the box was open waits again.
void App::trust_ask(const TrustAsk& a) {
    if (!a.held && a.files.empty()) return;  // (nothing waits any more)
    std::string asked = !a.held && !a.known ? "Trust " + a.dir + "'s scripts?\n\nThe folder is trusted, but these of its files were not approved yet, and wait until you trust them:\n\n"
                        : !a.held         ? "Trust " + a.dir + "'s new or changed files?\n\nThey are new or changed since you trusted the folder (a pull, a checkout), and wait until you trust them:\n\n"
                        : a.files.empty() ? "Trust " + a.top + "?\n\nIt has no files of its own that wait now. Trusting it lets what it gets later (its tasks, its scripts) run without asking.\n"
                                          : "Trust " + a.top + "?\n\nUntil you do, blit runs none of its own files. Trusting it lets these run, now and from now on:\n\n";
    for (const std::string& f : a.files) asked += "  " + f + "\n";
    for (const TrustAsk::Script& s : a.scripts)
        if (!s.head.empty()) asked += "\n" + s.named + ":\n" + s.head;
    asked += "\nTrust it only if you know where it came from: these can run any program as you.";
    if (!confirm(asked, "Trust", "Not now", false)) return;
    folder_trust(a.top);
    for (const TrustAsk::Script& s : a.scripts) folder_scripts_approve(s.dir, s.seen);
    trust_folder(a.dir);
}

// For a box that asks so that one thing may run (a task, a debugger's start
// file): the folder's other files that trusting it lets run too, named, and
// its scripts, which are shown and asked about by themselves after.
std::string App::trust_lets(const std::string& dir) {
    const std::string said = "Trusting the folder lets its tasks and launch configurations run, now and from now on";
    if (is_remote(dir))  // (not looked at while a box waits: a round trip to its machine for each)
        return said + ", and with them its Python (its .venv's, or uv's and the like) and its .gdbinit or .lldbinit, if it has them. Its .blit/env is asked about by itself.";
    std::vector<std::string> files, scripts;
    for (const std::string& f : trust_look(dir).files) {
        if (f.ends_with(".blit/init.lua") || f.ends_with(".blit/local.lua") || f.ends_with(".blit/env")) scripts.push_back(f);
        else if (!f.ends_with(".blit/run.json") && !f.ends_with(".blit/tasks.json") && !f.ends_with(".vscode's tasks")) files.push_back(f);
    }
    std::string out = said + (files.empty() ? "." : ", and with them:\n");
    for (const std::string& f : files) out += "\n  " + f;
    if (!scripts.empty()) out += (files.empty() ? " Its " : "\n\nIts ") + listed(scripts) + (scripts.size() == 1 ? " is" : " are") + " shown and asked about after.";
    return out;
}

// Trusted: remembered (trust.hpp), and what waited read now. The scripts
// approved are those a box showed (trust_ask): trusted for something else
// (to run a task, to debug), the folder's scripts are offered now.
void App::trust_folder(const std::string& dir) {
    const std::string top = trust_top(dir);
    folder_trust(top);
    project_env_forget(top);
    project_env_forget(dir);
    // (What these say of the project could not be asked for before. On
    // another machine they are looked for on a thread.)
    const auto says = [dir] { return bazel_workspace(dir) || fs_kind(path_join(dir, "spack.yaml")) == 1; };
    if (cfg_.lsp && !is_remote(dir)) {
        if (says()) lsp().lsp_restart();
    } else if (cfg_.lsp) {
        copy_thread([this, says](std::stop_token) {
            if (!says()) return;
            main_.post([this] {
                if (cfg_.lsp) lsp().lsp_restart();
            });
        });
    }
    std::string offer;
    if (const std::string* root = panel_root(); root && !root->empty()) {
        if (const std::string at = trust_key(*root); at == top || path_within(at, top)) {
            project_env_forget(*root);
            project_lua_.clear();
            if (script_) project_script(*root);
            if (is_remote(*root) || !folder_scripts_ok(*root)) offer = *root;
        }
    }
    build_changed();
    python().again(true);              // (its .venv's Python, now that it may be run)
    if (cfg_.git) git_->refresh();  // (git with the folder's own settings and hooks)
    notify("Trusted " + top + ": its own files run from now on");
    if (!offer.empty()) trust_check(offer, true);
}

void App::trust_here() {
    const std::string* root = panel_root();
    if (!root || root->empty()) return notify("Open a folder first", kWarn);
    if (folder_held_back(*root)) return trust_show(*root);
    auto show = [this, dir = *root](const TrustAsk& a) {
        if (!a.held && a.files.empty()) return notify(dir + " is trusted already");
        trust_ask(a);
    };
    if (!is_remote(*root)) return show(trust_look(*root));
    copy_thread([this, show, dir = *root](std::stop_token) {  // (its scripts are read there)
        main_.post([show, a = std::make_shared<TrustAsk>(trust_look(dir))] { show(*a); });
    });
}

// No longer trusted: the folder (its work tree), any it was trusted with (a
// folder it is in) and those trusted inside it. A choice that reaches past
// this folder is asked about first. What was running by its leave goes: its
// Lua (blit's own starts again without it), its environment in the language
// servers and kernels, its Python, git's programs. It is not offered again
// until blit is started again, or asked for.
void App::untrust_here() {
    const std::string* at = panel_root();
    if (!at || at->empty()) return notify("Open a folder first", kWarn);
    const std::string root = *at, top = trust_top(root);
    const std::vector<std::string> all = folder_trust_covers(top);
    if (all.empty()) return notify(root + " is not trusted" + (cfg_.trust_projects ? "" : ", but trust.projects is off: every folder's own files run"), cfg_.trust_projects ? 0 : kWarn);
    std::string others;
    for (const std::string& f : all)
        if (f != top && f != trust_key(root)) others += "  " + f + "\n";
    if (!others.empty() && !confirm("Stop trusting " + top + "?\n\nIt is trusted together with these, which stop being trusted too:\n\n" + others, "Stop trusting", "Cancel", false)) return;
    if (std::string why; !folder_untrust(top, &why)) return notify(top + " is still trusted: " + why, kError);
    folder_trust_later(top);
    folder_trust_later(root);
    project_env_forget(top);
    project_env_forget(root);
    if (cfg_.lsp) lsp().lsp_restart();  // (started with its environment, and its compilers to ask)
    if (cfg_.trust_projects && !project_lua_.empty()) {  // (what its files set up, and what else they did in blit's Lua, until that starts again)
        ScriptApi::setups_follow(*this, root);
        script_restart();
    }
    build_changed();
    python().again(true);
    if (cfg_.git) git_->refresh();
    if (!cfg_.trust_projects) return notify("Stopped trusting " + top + ", but trust.projects is off: every folder's own files run", kWarn);
    notify("Stopped trusting " + top + ": none of its own files run from now on (a program already running goes on)");
}

// .blit/local.lua is the user's own, for this machine: offered to be kept
// out of git (a line in .blit/.gitignore) when git would commit it.
void App::local_ignored_check(const std::string& dir) {
    if (folder_work_tree(dir).empty()) return;
    script_run({"git", "check-ignore", "-q", ".blit/local.lua"}, dir, [this, dir](int code, const std::string&, const std::string&) {
        if (code != 1) return;  // (0: ignored; else not git's to say)
        notify_act(dir + "/.blit/local.lua is not ignored by git: it would be committed with the project", kWarn, "Ignore it", [this, dir] {
            std::string was, err;
            fs_read(dir + "/.blit/.gitignore", &was);
            if (!was.empty() && !was.ends_with("\n")) was += "\n";
            if (!fs_write(dir + "/.blit/.gitignore", was + "local.lua\n", &err)) return notify("Could not write .blit/.gitignore: " + err, kError);
            notify("local.lua is in .blit/.gitignore now");
        });
    });
}

// Made with a line on what it is, and .blit/.gitignore made to leave it out.
void App::local_settings_open() {
    const std::string* root = panel_root();
    if (!root || root->empty() || is_remote(*root)) return notify("Open a folder of this machine first", kWarn);
    const std::string dir = *root + "/.blit", file = dir + "/local.lua";
    std::string err;
    if (fs_kind(file) != 1) {
        if (!fs_mkdirs(dir, &err) ||
            !fs_write(file, "-- This project's settings for you alone (kept out of git: .blit/.gitignore). Read after .blit/init.lua, over it.\n-- blit.opt.editor.tab_width = 4\n", &err))
            return notify("Could not make " + file + ": " + err, kError);
        if (const FolderScripts now = folder_scripts(*root); now.contains(".blit/local.lua")) folder_scripts_approve(*root, {{".blit/local.lua", now.at(".blit/local.lua")}});  // (made here)
        std::string ignore;
        fs_read(dir + "/.gitignore", &ignore);
        if (ignore.find("local.lua") == std::string::npos) {
            if (!ignore.empty() && !ignore.ends_with("\n")) ignore += "\n";
            (void)fs_write(dir + "/.gitignore", ignore + "local.lua\n", &err);  // (a convenience: local.lua is written either way)
        }
    }
    open_path(file.c_str());
}

BLIT_COMMANDS(Files, 200) {
    cmds.own("Open a folder\xE2\x80\xA6", {key(SDLK_O, kP | kS)}, [this] {
        if (!desktop().native_dialog(kFindFolder)) find_open(kFindFolder);
    });
    cmds.own("Add a folder beside the project\xE2\x80\xA6", {}, [this] { opt_.notes ? notes().folder_add() : session_folders().add(); });
    cmds.own("Remove a folder added beside the project\xE2\x80\xA6", {}, [this] { opt_.notes ? notes().folders_choose() : session_folders().remove(); });
    cmds.own("Open a folder in a new window\xE2\x80\xA6", {}, [this] { session_folders().window(); });
    // (From a remote project's window too: its folders are this machine's, not the server's.)
    cmds.own("Open a folder on this machine\xE2\x80\xA6", {}, [this] {
        const std::string home = home_dir();
        find_open(kFindFolder, home.size() > 1 ? home + "/" : "/");
    });
    cmds.own("Extract the archive chosen in Files to\xE2\x80\xA6", {}, [this] { archives().extract_to(panel_selected()); });
    cmds.own("New project\xE2\x80\xA6", {key(SDLK_N, kP | kA)}, [this] { project_anywhere(); });
    cmds.own("Save as\xE2\x80\xA6", {key(SDLK_S, kP | kS)}, [this] { save_as(); });
    cmds.own("Edit the folder as text", {}, [this] { dired().here(); });
    cmds.own("Save all", {key(SDLK_S, kP | kA)}, [this] { save_all(); });
    cmds.own("Save with sudo", {}, [this] { desktop().save_sudo(); });
}

BLIT_COMMANDS(Session, 1800) {
    cmds.own("Trust this folder", {}, [this] { trust_here(); });
    cmds.own("Stop trusting this folder", {}, [this] { untrust_here(); });
    cmds.own("Open the project's private settings (.blit/local.lua)", {}, [this] { local_settings_open(); });
    cmds.own("Open a project settings file\xE2\x80\xA6", {}, [this] { project_files().pick(); });
}

}  // namespace blit
