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
// trusted), .blit/local.lua kept out of git, and layouts kept by name.
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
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
#include "appcommands.hpp"
#include "apparchive.hpp"
#include "appdesktop.hpp"
#include "appdired.hpp"
#include "appprojects.hpp"
#include "appvim.hpp"
#include "appterm.hpp"
#include "appdebug.hpp"
#include "applsp.hpp"
#include "appmarkdown.hpp"
#include "appremote.hpp"
#include "apppython.hpp"
#include "appscratch.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "trust.hpp"
#include "termtabs.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr std::string_view kFirstLine = "blit session 1";

// The folder sessions are kept in, and the list of what was opened lately,
// or nothing if this run keeps none (see the top of the file, and recent_file()
// in appstart.cpp, whose rule this is).
std::string recent_path(const Options& opt) {
    if (const char* p = std::getenv("BLIT_RECENT_FILE"); p && *p) return p;
    if (opt.bench || opt.script || opt.shot || opt.off_w > 0) return {};
    return grammar_dir() + "/recent";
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
    u64 h = 1469598103934665603ull;
    for (const char c : folder) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char name[24];
    std::snprintf(name, sizeof name, "/%016llx", static_cast<unsigned long long>(h));
    return dir + name;
}

// Its unsaved snapshots' folder (a file each, named in the session's "snap" lines).
std::string snap_dir(const std::string& dir, const std::string& folder) { return session_file(dir, folder) + ".unsaved"; }

// A file here: its change time (0: not there).
i64 path_stamp(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

// Its Vim state's (registers, marks, history, jumps: Vim::state_text), beside it.
std::string vim_state_file(const std::string& dir, const std::string& folder) { return session_file(dir, folder) + ".vim"; }

// A folder as sessions know it: whole, with no slash at its end.
std::string folder_key(const std::string& path) {
    std::string out = full_path(path);
    while (out.size() > 1 && out.back() == '/') out.pop_back();
    return out;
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

// A file written whole: beside itself, then put in its place, so that a
// crash or a full disk as it is written leaves the one before, never half
// of one (App::state_file_write).
bool write_whole(const std::string& path, std::string_view text) {
    if (const size_t slash = path.find_last_of('/'); slash != std::string::npos) SDL_CreateDirectory(path.substr(0, slash).c_str());  // (and the folders above it)
    const std::string tmp = path + ".tmp" + std::to_string(::getpid());  // (two blits on one folder each write whole files)
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) == 0 && ok && std::rename(tmp.c_str(), path.c_str()) == 0) return true;
    std::remove(tmp.c_str());
    return false;
}

void write_file(const std::string& path, const std::string& text) { write_whole(path, text); }

// The same, of a document's pieces (buf.snapshot), written as they are.
void write_pieces(const std::string& path, const std::vector<Piece>& pieces) {
    if (const size_t slash = path.find_last_of('/'); slash != std::string::npos) SDL_CreateDirectory(path.substr(0, slash).c_str());
    const std::string tmp = path + ".tmp" + std::to_string(::getpid());
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    bool ok = true;
    for (const Piece& p : pieces) ok = ok && std::fwrite(p.p, 1, p.len, f) == p.len;
    if (std::fclose(f) == 0 && ok) std::rename(tmp.c_str(), path.c_str());
    else std::remove(tmp.c_str());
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
    };
    std::string folder;
    bool panel = false, panel_open = false;
    std::string panel_tab, build;
    int panel_cols = 0;
    std::vector<std::string> debug;  // the breakpoints and the expressions watched, a line each
    std::map<std::string, std::string> langs;  // the language chosen for a file (from the status bar), by its path
    std::vector<std::pair<std::string, std::string>> python;  // the Python chosen for a project (or a subproject): its folder, the Python
    std::vector<std::string> pins;  // the files pinned, in order
    std::map<std::string, FileUse> uses;  // the files used lately (Go to file's ranking), by path
    std::map<std::string, std::vector<std::pair<u64, u64>>> folds;  // each file's folds closed: their header lines and last lines (from 0), by path
    std::vector<std::string> terms;  // the folders the terminals' shells were in, in their order
    std::vector<std::string> roots;  // the session's other folders, beside the first (appprojects.cpp)
    std::map<std::string, std::vector<std::string>> run_args;  // the arguments each run configuration was run with ("Run with arguments…"), newest first
    std::vector<std::pair<std::string, std::string>> paths;  // the paths printed mapped to the project's (the debugger's sources chosen)
    // Unsaved snapshots: the snapshot's file, where the cursor was, the
    // file's change time then, its path ("": a new file).
    struct Snap {
        std::string name, path;
        u64 line = 0, col = 0;
        i64 stamp = 0;
    };
    std::vector<Snap> snaps;
    std::unique_ptr<Node> root;

    // Reads one; false if it is not a session of this folder.
    bool parse(std::string_view text, const std::string& want) {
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
            if (f[0] == "build" && l.size() > 6) build = l.substr(6);  // (the task's key, which has a tab in it)
            if (f[0] == "break" || f[0] == "breakoff" || f[0] == "function" || f[0] == "watch" || f[0] == "valfmt" || f[0] == "exception" || f[0] == "console") debug.emplace_back(l);  // (appdebug.cpp reads them)
            if (f[0] == "lang" && f.size() >= 3) langs[std::string(fields(l, 3)[2])] = f[1];  // lang, the language, the path (last: it may have tabs)
            if (f[0] == "python" && f.size() >= 3) python.emplace_back(f[1], fields(l, 3)[2]);  // python, the folder, the Python (a command may have tabs)
            if (f[0] == "pin" && f.size() >= 2 && pins.size() < 4) pins.emplace_back(fields(l, 2)[1]);  // pin, the path (it may have tabs)
            if (f[0] == "snap" && f.size() >= 4) {  // snap, its file, the line, the byte in it, the change time, the path (last: it may have tabs; "" for a new file)
                const std::vector<std::string_view> x = fields(l, 6);
                if (x.size() == 6 && !x[1].empty() && x[1].find('/') == std::string_view::npos)
                    snaps.push_back({std::string(x[1]), std::string(x[5]), static_cast<u64>(std::max(0.0, number(x[2]))), static_cast<u64>(std::max(0.0, number(x[3]))),
                                     std::strtoll(std::string(x[4]).c_str(), nullptr, 10)});  // (nanoseconds: more than a double holds)
            }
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
            if (f[0] == "term" && f.size() >= 2 && terms.size() < 16) terms.emplace_back(fields(l, 2)[1]);  // term, the folder (it may have tabs)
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
        const std::vector<std::string_view> p = fields(lines[i], 4);
        n->front = p.size() > 1 ? static_cast<size_t>(number(p[1])) : 0;
        n->focused = p.size() > 2 && p[2] == "1";
        n->zoom = p.size() > 3 ? static_cast<int>(number(p[3])) : 0;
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
            if (!is_remote(f.path)) {  // (another machine's: found out when it is read)
                struct stat st;
                if (::stat(f.path.c_str(), &st) != 0 || S_ISDIR(st.st_mode)) return true;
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
    std::string recent;  // and the list of what was opened lately
    std::string folder;  // the project folder whose session this window holds ("": none)
    std::map<std::string, int> tabs;           // each folder's tab count, as Recent shows it
    std::map<std::string, std::string> wrote;  // what this run last wrote for a folder (newer than its file while that is on its way)
    std::map<std::string, std::string> vim_wrote;  // and of its Vim state
    // The unsaved snapshots of this window's folder: each tab's file and the
    // revision of its text it was written at; the files kept, as last written.
    struct Kept {
        std::string name;
        u64 rev = 0;
        u64 at_ns = 0;  // (when its text was last taken: one over 64 MB is taken once a minute at most)
    };
    std::map<u64, Kept> snaps;
    std::set<std::string> snap_files;
    // Another machine's files' snapshots, waiting for their files to come
    // (snap_remote_opened): each one's text, and where it was.
    struct Waiting {
        std::string name, path, text;
        u64 line = 0, col = 0;
        i64 stamp = 0;
    };
    std::vector<Waiting> waiting;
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
        fetcher = std::jthread([this, wake, recent_file = recent, sessions = dir] {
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
            writer = std::jthread([this](std::stop_token stop) {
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
                    else write_file(job.file, job.text);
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

void App::session_create() {
    session_ = std::make_shared<SessionUi>();
    SessionUi& u = *session_;
    u.dir = sessions_dir(opt_);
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

// A folder opened to work in. The folder the window had keeps its session;
// this one's comes back, if it has one and this one is not already the
// window's. True if it came back.
bool App::project_open(const std::string& path) {
    SessionUi& u = *session_;
    const std::string dir = folder_key(path);
    if (dir.empty()) return false;
    remote().unreached_drop(dir);
    const bool same = dir == u.folder;
    if (!same) session_save();
    panel_set_workdir(dir);
    recent_add(dir, true);
    if (same) return false;
    if (panel_has_extras()) panel_extras_set({});  // (the last folder's others: kept in its session; this one's come with it)
    const std::string was = u.folder;
    u.folder = dir;
    pins_.clear();  // (the last folder's: kept in its session)
    run_args_.clear(), path_learned_.clear(), path_chosen_.clear();  // (and these)
    // (Its breakpoints and watches too: another project's main.c stopped in
    // this one's, matched by the file's name, and a folder with no session
    // kept the last folder's.)
    debug().session_take({});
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
        return false;
    }
    session_apply(st);
    snap_restore(st);
    return true;
}

// ---------------------------------------------------------------- writing

// The window as a session: a line for each split and each of its files,
// in the order of the tree (a split of two, then its halves).
std::string App::session_text(const std::string& extra) {
    SessionUi& u = *session_;
    size_t count = 0;
    auto kept = [](const Doc& d) { return !d.ed.path.empty() && d.title.empty() && d.ed.path.find('\n') == std::string::npos; };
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
            } else if (!d.image && !d.pdf && !d.table) {
                const u64 cur = std::min(caret_in(p, d).cursor, d.ed.buf.size());
                line = d.ed.buf.line_of(cur);
                col = cur - d.ed.buf.line_start(line);
                top = view_line(p, d, top);  // (rows are lines only where nothing wraps or is folded)
            }
            char nums[96];
            std::snprintf(nums, sizeof nums, "file\t%llu\t%llu\t%.2f\t%.2f\t", static_cast<unsigned long long>(line), static_cast<unsigned long long>(col),
                          std::max(0.0, top), std::max(0.0, left));
            files += nums + full_path(d.ed.path) + "\n";
            ++shown;
        }
        if (!shown) return {};
        count += shown;
        // (A split zoomed to a size of its own: the points more or fewer than the window's.)
        return "pane\t" + std::to_string(front) + "\t" + (n->pane == pane_ ? "1" : "0") + (p.zoom ? "\t" + std::to_string(p.zoom) : std::string()) + "\n" + files;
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
            if (!kept(*d) || d->folds.empty() || d->loading || !folded.insert(full_path(d->ed.path)).second) continue;
            d->folds.sync(d->ed.buf, d->ed.revision());
            std::string list;
            for (const Folds::Fold& f : d->folds.all())
                list += (list.empty() ? "" : ",") + std::to_string(d->ed.buf.line_of(f.head)) + "-" + std::to_string(d->ed.buf.line_of(f.end));
            if (!list.empty()) out += "fold\t" + list + "\t" + full_path(d->ed.path) + "\n";
        }
    // The terminals' shells (not a task's, a monitor's, a followed file's or
    // the Python console), by the folder each is in now: opened there again.
    for (Doc* d : terms().all())
        if (!TermTabs::keep(*d->term) && !TermTabs::follow(*d->term) && !TermTabs::stream(*d->term) && !TermTabs::python(*d->term) && !TermTabs::ended(*d->term))
            if (const std::string dir = TermTabs::cwd_now(*d->term); !dir.empty() && dir.find('\n') == std::string::npos) out += "term\t" + dir + "\n";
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
            if (kept(*d) && !d->lang.empty() && d->lang.find_first_of("\t\n") == std::string::npos && said.insert(full_path(d->ed.path)).second)
                out += "lang\t" + d->lang + "\t" + full_path(d->ed.path) + "\n";
    return out + extra + splits;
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
        if (l == kFirstLine || l.starts_with("folder\t") || l.starts_with("panel\t")) head += std::string(l) + "\n";
        else if (l.starts_with("H\t") || l.starts_with("V\t") || l.starts_with("pane\t") || l.starts_with("file\t")) splits += std::string(l) + "\n";
    }
    return head + "dock\t" + (dock_pane() ? "1" : "0") + "\n" + splits;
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
    if (dock && !dock_pane()) dock_show(pane_);
    else if (!dock && text.find("\ndock\t0\n") != std::string::npos && dock_pane()) dock_hide();
    place_panes(px_w_, px_h_);
    dirty_ = true;
    return true;
}

// The project folder's session, as things are now; written on the
// writer's thread (on quit, blit waits for it before it goes).
void App::session_save(SaveWhy why) {
    SessionUi& u = *session_;
    if (why == kSaveQuit) {
        scratch().keep();  // (the scratch tabs, kept whatever the session does)
        for (Doc* d : open_docs()) undo_keep(*d);  // (and each saved file's undo history)
    }
    if (u.folder.empty() || u.dir.empty() || !cfg_.restore) return;
    // The unsaved snapshots: each tab with changes not saved (a new file's
    // too, one here or nowhere yet, or on another machine: kept here), its
    // text written again only when it has changed since. Its pieces are
    // taken here (no copy of the text: typing in a file of tens of MB does
    // not stop at each), and written out on the writer's thread, the
    // editor holding on to their bytes until they are. One over 64 MB is
    // written once a minute at most; one over 1 GB is not kept. When the
    // folder changes, its tabs go with the window to the next one, and none
    // is kept here.
    struct Taken {
        std::vector<Piece> pieces;
        std::shared_ptr<void> held;  // (the editor waits for this before it lets the bytes go)
    };
    std::map<std::string, std::shared_ptr<Taken>> texts;  // (the snapshots to write: their files' texts)
    std::set<std::string> keep;
    std::string lines;
    std::map<u64, SessionUi::Kept> snaps;
    const u64 now = now_ns();
    bool later = false;  // (a large one's text not taken this time: the timer set again for it)
    if (why != kSaveAway && !(why == kSaveQuit && quit_discard_))
        for (Doc* d : open_docs()) {
            if (!d->ed.modified() || d->drawn_over() || d->nb || d->loading || !d->title.empty()) continue;
            if (scratch().kept(*d)) continue;  // (kept as a scratch tab: appscratch.cpp)
            if (d->ed.buf.size() > (1ull << 30) || d->ed.path.find('\n') != std::string::npos) continue;
            SessionUi::Kept k;
            if (const auto was = u.snaps.find(d->id); was != u.snaps.end()) k = was->second;
            else k.name = std::to_string(::getpid()) + "-" + std::to_string(++u.snap_seq), k.rev = ~0ull;
            if (k.rev != d->ed.revision()) {
                if (why == kSaveTimer && d->ed.buf.size() > (64u << 20) && k.at_ns && now - k.at_ns < 60'000'000'000ull) {
                    later = true;
                } else {
                    auto t = std::make_shared<Taken>();
                    d->ed.buf.snapshot(&t->pieces);
                    t->held = d->ed.piece_readers.hold();
                    texts[k.name] = std::move(t);
                    k.rev = d->ed.revision(), k.at_ns = now;
                }
            }
            keep.insert(k.name);
            const u64 cur = std::min(d->ed.cursor(), d->ed.buf.size()), line = d->ed.buf.line_of(cur);
            const std::string path = d->ed.path.empty() ? std::string() : full_path(d->ed.path);
            // (Its file's time of change as it was: another machine's as
            // its agent last said it, asked again when it is opened.)
            const i64 stamp = path.empty() ? 0 : is_remote(path) ? d->disk_stamp : path_stamp(path);
            lines += "snap\t" + k.name + "\t" + std::to_string(line) + "\t" + std::to_string(cur - d->ed.buf.line_start(line)) + "\t" + std::to_string(stamp) + "\t" +
                     path + "\n";
            snaps[d->id] = std::move(k);
        }
    if (why != kSaveAway && !(why == kSaveQuit && quit_discard_))
        for (const SessionUi::Waiting& w : u.waiting) {  // (another machine's, not come yet: kept as they were)
            keep.insert(w.name);
            lines += "snap\t" + w.name + "\t" + std::to_string(w.line) + "\t" + std::to_string(w.col) + "\t" + std::to_string(w.stamp) + "\t" + w.path + "\n";
        }
    if (later && !snap_due_ns_) snap_due_ns_ = now + 60'000'000'000ull;
    std::string text = session_text(lines);
    std::string vim = cfg_.modal ? modal().state_text() : std::string();  // (with Vim off, the state a run with it kept is left as it is)
    const bool same = u.wrote.contains(u.folder) && u.wrote[u.folder] == text && texts.empty() && keep == u.snap_files &&
                      (!cfg_.modal || (u.vim_wrote.contains(u.folder) && u.vim_wrote[u.folder] == vim));
    u.snaps = why == kSaveAway ? std::map<u64, SessionUi::Kept>{} : std::move(snaps);
    if (why == kSaveTimer && same) return;  // (nothing new since)
    // The snapshots first, the session that names them after (on the writer, in turn).
    if (!texts.empty() || keep != u.snap_files)
        u.run([folder = snap_dir(u.dir, u.folder), texts = std::move(texts), keep] {
            for (const auto& [name, t] : texts) {
                write_pieces(folder + "/" + name, t->pieces);
                t->held.reset();  // (done with the editor's bytes)
            }
            if (DIR* dir = ::opendir(folder.c_str())) {  // (those no tab has now, and any a write left half done)
                std::vector<std::string> gone;
                while (const dirent* e = ::readdir(dir))
                    if (e->d_name[0] != '.' && !keep.contains(e->d_name)) gone.push_back(e->d_name);
                ::closedir(dir);
                for (const std::string& name : gone) std::remove((folder + "/" + name).c_str());
                if (keep.empty()) ::rmdir(folder.c_str());
            }
        });
    u.snap_files = std::move(keep);
    if (why == kSaveAway) u.snap_files.clear();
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

}  // namespace

void App::snap_note() {
    if (!snap_due_ns_ && !session_->folder.empty() && !session_->dir.empty() && cfg_.restore) snap_due_ns_ = now_ns() + snap_every_ns();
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

// The folder's snapshots, after its tabs have come back: a file's text put
// back in its tab (one edit: undo goes back to what is on disk), unless the
// file has changed since, when the text goes in a new tab and that is said;
// a new file's in a new tab.
void App::snap_restore(const Session& st) {
    SessionUi& u = *session_;
    if (st.snaps.empty()) return;
    const std::string folder = snap_dir(u.dir, u.folder);
    for (const Session::Snap& s : st.snaps) {
        const std::string file = folder + "/" + s.name;
        if (path_stamp(file) == 0) continue;
        const std::string text = read_file(file);
        Doc* d = nullptr;
        bool kept = false;
        if (is_remote(s.path) && s.stamp != 0) {
            // (Its file comes from its machine on a thread: the text put
            // back once it has, if it has not changed there since.)
            u.waiting.push_back({s.name, s.path, text, s.line, s.col, s.stamp});
            Pane* where = nullptr;
            size_t index = 0;
            if (!find_open(s.path, &where, &index)) open_path(s.path.c_str());
            else if (Doc* there = where->docs[index].get(); !there->loading) snap_remote_opened(*there);
            continue;
        }
        if (!s.path.empty() && path_stamp(s.path) == s.stamp && s.stamp != 0) {
            Pane* where = nullptr;
            size_t index = 0;
            if (find_open(s.path, &where, &index)) {
                focus_pane(where);
                tab_show(index);
            } else {
                open_path(s.path.c_str());
            }
            if (pane_->doc && pane_->doc->ed.path == s.path && !pane_->doc->loading) d = pane_->doc;
        }
        if (d) {
            Editor& ed = d->ed;
            ed.begin_group();
            ed.replace(0, ed.buf.size(), text);
            ed.end_group();
            kept = true;
        } else {
            tab_new();
            d = pane_->doc;
            d->ed.insert(text);
            if (!s.path.empty()) {
                const size_t slash = s.path.find_last_of('/');
                notify(s.path.substr(slash == std::string::npos ? 0 : slash + 1) + " changed on disk after blit kept its unsaved changes: they are in a new tab", 1);
            }
        }
        Editor& ed = d->ed;
        const u64 last = ed.buf.line_count() ? ed.buf.line_count() - 1 : 0, line = std::min(s.line, last), start = ed.buf.line_start(line);
        ed.move_to(std::min(start + s.col, ed.line_end(line)), false);
        if (kept || s.path.empty()) u.snaps[d->id] = {s.name, ed.revision()};  // (the same file kept, until it changes)
    }
    u.snap_files.clear();  // (those on disk now: the next snapshot keeps those it still wants, and the rest go)
    for (const Session::Snap& s : st.snaps) u.snap_files.insert(s.name);
    scroll_to_cursor(true);
    dirty_ = true;
}

// A file from another machine in its tab: the snapshot of its unsaved
// changes put back, if one waits for it and the file there is as it was;
// else in a new tab, and said.
void App::snap_remote_opened(Doc& d) {
    if (!session_ || session_->waiting.empty()) return;
    SessionUi& u = *session_;
    const auto it = std::ranges::find_if(u.waiting, [&](const SessionUi::Waiting& w) { return w.path == full_path(d.ed.path); });
    if (it == u.waiting.end()) return;
    const SessionUi::Waiting w = std::move(*it);
    u.waiting.erase(it);
    Doc* into = &d;
    if (d.disk_stamp == w.stamp && !d.read_only) {
        d.ed.begin_group();
        d.ed.replace(0, d.ed.buf.size(), w.text);
        d.ed.end_group();
        u.snaps[d.id] = {w.name, d.ed.revision()};
    } else {
        tab_new();
        into = pane_->doc;
        into->ed.insert(w.text);
        const size_t slash = w.path.find_last_of('/');
        notify(w.path.substr(slash == std::string::npos ? 0 : slash + 1) + " changed on its machine after blit kept its unsaved changes: they are in a new tab", 1);
    }
    Editor& ed = into->ed;
    const u64 last = ed.buf.line_count() ? ed.buf.line_count() - 1 : 0, line = std::min(w.line, last), start = ed.buf.line_start(line);
    ed.move_to(std::min(start + w.col, ed.line_end(line)), false);
    snap_note();  // (written again as this window's)
    dirty_ = true;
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
    dirty_ = true;
}

// The window as the session has it. A tab already open that the session
// has is taken as it is (its changes, its undo, its view); one that must
// stay (see must_stay) goes to the split that gets the keyboard; the rest
// are closed. A file here is read now; one on another machine gets its tab
// now and its text when the connection is up (as any file there does).
void App::session_apply(Session& st) {
    SessionUi& u = *session_;
    std::set<std::string> seen;
    const size_t files = Session::prune(st.root, seen);
    if (files > 0) {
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
                const std::string full = d->ed.path.empty() || !d->title.empty() ? std::string() : full_path(d->ed.path);
                if (!full.empty() && seen.contains(full) && !have.contains(full)) have[full] = std::move(d);
                else if (const auto same = have.find(full); !full.empty() && same != have.end() && same->second.get() == d.get()) d.reset();  // (shown in two splits: one document)
                else if (std::ranges::any_of(stay, [&](const std::shared_ptr<Doc>& x) { return x.get() == d.get(); })) d.reset();
                else if (must_stay(*d) || layout_applying_) stay.push_back(std::move(d));  // (a layout leaves the files it does not have open, with the keyboard's split)
                else if (std::ranges::find(gone, d.get()) == gone.end()) gone.push_back(d.get()), forget_doc(d.get());
            }
            p->docs.clear();
            p->doc = nullptr;
        }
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
                    if (!open_path(f.path.c_str()) || p->doc->ed.path.empty()) continue;
                    Doc& d = *p->doc;
                    if (d.loading) {  // another machine's: where it goes, once it is here
                        d.goto_line = f.line;
                        d.goto_col = f.col;
                        d.goto_utf16 = false;
                        u.views[d.id] = {f.top, f.left};
                    } else if (!d.image && !d.pdf && !d.table) {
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
                const auto it = d->ed.path.empty() ? st.langs.end() : st.langs.find(full_path(d->ed.path));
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
    if (!st.terms.empty()) {
        bool shells = false;
        for (Doc* d : terms().all()) shells |= !TermTabs::keep(*d->term) && !TermTabs::stream(*d->term) && !TermTabs::follow(*d->term) && !TermTabs::ended(*d->term);
        if (!shells) term_restore(st.terms);
    }
    if (st.panel) panel_session_set(st.panel_open, st.panel_tab, st.panel_cols);
    if (!layout_applying_ && !st.roots.empty()) panel_extras_set(st.roots);  // (the folder's others, beside it)
    if (!layout_applying_) {  // (a layout is the arrangement alone: the rest of the session stays as it is)
        if (!st.build.empty()) builds().build_choose(st.build);
        debug().session_take(st.debug);
        python().session_take(st.python);
        pins_ = std::move(st.pins);
        for (auto& [path, use] : st.uses) uses_.try_emplace(path, use);  // (what this window has counted since is newer)
        u.tabs[st.folder] = static_cast<int>(files);
    }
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

// What of a folder's own waits for it to be trusted (trust.hpp), what it
// has of it, as the message says it. Any thread: a folder on another
// machine is looked at there.
std::vector<std::string> held_files(const std::string& dir) {
    std::vector<std::string> out;
    const bool here = !is_remote(dir);
    auto is_file = [&](const std::string& rel) { return fs_kind(dir + "/" + rel) == 1; };
    for (const char* f : {".blit/init.lua", ".blit/local.lua", ".blit/env", ".blit/run.json", ".blit/tasks.json"})
        if ((here || (std::string_view(f) != ".blit/init.lua" && std::string_view(f) != ".blit/local.lua")) && is_file(f)) out.emplace_back(f);
    if (is_file(".vscode/tasks.json") || is_file(".vscode/launch.json")) out.emplace_back(".vscode's tasks");
    for (const char* v : {".venv", "venv"})
        if (is_file(std::string(v) + "/bin/python")) {
            out.push_back(std::string(v) + "'s Python");
            break;
        }
    for (const char* f : {".gdbinit", ".lldbinit"})
        if (is_file(f)) out.emplace_back(f);
    // (Its git's: hooks it would run, and programs its own settings name.)
    if (const std::string top = folder_work_tree(dir); here && !top.empty()) {
        bool hooks = false;
        for (const DirEntry& e : list_dir(top + "/.git/hooks")) hooks |= !e.dir && !e.name.ends_with(".sample");
        std::string config;
        bool runs = false;
        if (fs_read(top + "/.git/config", &config, 1u << 20)) {
            for (char& c : config) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const char* k : {"fsmonitor", "hookspath", "pager", "sshcommand", "askpass", "helper", "textconv", "external", "driver", "clean", "smudge", "process", "program",
                                  "uploadpack", "receivepack", "editor", "gitproxy"})
                runs |= config.find(k) != std::string::npos;
        }
        if (hooks) out.emplace_back("its git hooks");
        if (runs) out.emplace_back("programs its .git/config names");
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
    if (!fs_read(path, &text, 4096)) return {};
    std::string out;
    int lines = 0;
    for (size_t at = 0; at < text.size() && lines < 12; ++lines) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        out += "    " + text.substr(at, std::min<size_t>(nl - at, 100)) + "\n";
        at = nl + 1;
        if (lines == 11 && at < text.size()) out += "    \xE2\x80\xA6\n";
    }
    return out;
}

}  // namespace

// Once a folder is the one worked in: one not trusted (or whose .blit files
// changed since it was) that has something of its own that waits is
// offered, in a message (nothing waits on it). A folder on another machine
// is looked at there first, on a thread.
void App::trust_check(const std::string& dir) {
    if (dir.empty()) return;
    const std::string top = trust_top(dir);
    if (folder_trust_asked(top)) return;
    if (!is_remote(dir)) return trust_offer(dir, held_files(dir));
    folder_trust_later(top);  // (asked once, whatever the thread finds)
    copy_thread([this, dir](std::stop_token) {
        std::vector<std::string> files = folder_held_back(dir) || !folder_scripts_ok(dir) ? held_files(dir) : std::vector<std::string>{};
        main_.post([this, dir, files = std::move(files)] {
            if (const std::string* root = panel_root(); root && *root == dir) trust_offer(dir, files, true);
        });
    });
}

// Asked once a run, in a message with a button that opens a box saying what
// would run, with Trust and Not now: nothing is trusted by a click on the
// message itself. Letting it go is "not now".
void App::trust_offer(const std::string& dir, const std::vector<std::string>& found, bool looked) {
    const std::string top = trust_top(dir);
    if (!looked && folder_trust_asked(top)) return;
    const bool held = folder_held_back(dir);
    std::vector<std::string> files = found;
    if (!held) {
        if (folder_scripts_ok(dir)) return;
        // (Trusted, but its .blit/init.lua or .blit/env changed since: those.)
        std::erase_if(files, [](const std::string& f) { return f != ".blit/init.lua" && f != ".blit/env"; });
    }
    folder_trust_later(top);
    if (files.empty()) return;
    const std::string text = held ? top + " is not trusted, so blit runs none of its own files: " + listed(files) +
                                        ". Trust\xE2\x80\xA6 shows them, with Trust and Not now (\"Trust this folder\" in the command search asks again)."
                                  : dir + "/" + listed(files) + " changed since you trusted the folder, so it waits. Trust\xE2\x80\xA6 shows it, with Trust and Not now.";
    notify_act(text, kWarn, "Trust\xE2\x80\xA6", [this, dir, files] { trust_ask(dir, files); });
}

// The box the message opens: what trusting the folder would let run, the
// start of its .blit/init.lua and .blit/env shown; Trust or Not now.
void App::trust_ask(const std::string& dir, const std::vector<std::string>& files) {
    const std::string top = trust_top(dir);
    const bool held = folder_held_back(dir);
    std::string asked = held ? "Trust " + top + "?\n\nUntil you do, blit runs none of its own files. Trusting it lets these run, now and from now on:\n\n"
                             : "Trust " + dir + "'s changed files?\n\nThey changed since you trusted the folder (a pull, a checkout), and wait until you trust them:\n\n";
    for (const std::string& f : files) asked += "  " + f + "\n";
    for (const char* f : {".blit/init.lua", ".blit/env"})
        if (std::ranges::find(files, std::string(f)) != files.end())
            if (const std::string head = file_head(dir + "/" + f); !head.empty()) asked += "\n" + std::string(f) + ":\n" + head;
    asked += "\nTrust it only if you know where it came from: these can run any program as you.";
    if (!confirm(asked, "Trust", "Not now", false)) return;
    trust_folder(dir);
}

// Trusted: remembered (trust.hpp), the folder worked in's own .blit files
// as they are now with it, and what waited read now.
void App::trust_folder(const std::string& dir) {
    const std::string top = trust_top(dir);
    folder_trust(top);
    folder_scripts_approve(dir);
    project_env_forget(top);
    if (const std::string* root = panel_root(); root && (*root == top || root->starts_with(top + "/"))) {
        folder_scripts_approve(*root);
        project_env_forget(*root);
        project_lua_.clear();
        if (script_) project_script(*root);
    }
    build_changed();
    python().again(true);              // (its .venv's Python, now that it may be run)
    if (cfg_.git) git_->refresh();  // (git with the folder's own settings and hooks)
    notify("Trusted " + top + ": its own files run from now on");
}

void App::trust_here() {
    const std::string* root = panel_root();
    if (!root || root->empty()) return notify("Open a folder first", kWarn);
    if (!folder_held_back(*root) && folder_scripts_ok(*root)) return notify(*root + " is trusted already");
    trust_folder(*root);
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
        std::string ignore;
        fs_read(dir + "/.gitignore", &ignore);
        if (ignore.find("local.lua") == std::string::npos) {
            if (!ignore.empty() && !ignore.ends_with("\n")) ignore += "\n";
            (void)fs_write(dir + "/.gitignore", ignore + "local.lua\n", &err);  // (a convenience: local.lua is written either way)
        }
    }
    open_path(file.c_str());
}

// ---------------------------------------------------------------- layouts by name

namespace {

// Where a project's layouts are kept: blit's cache, by a hash of the folder.
std::string layouts_dir(const std::string& folder) {
    u64 h = 1469598103934665603ull;
    for (const char c : folder) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char name[32];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(h));
    return cache_dir() + "/layouts/" + name;
}

bool layout_name_ok(const std::string& name) {
    if (name.empty() || name.size() > 60 || name[0] == '.') return false;
    for (const char c : name)
        if (c == '/' || c == '\\' || c == '\n' || static_cast<unsigned char>(c) < 0x20) return false;
    return true;
}

}  // namespace

std::vector<std::string> App::layout_names() {
    std::vector<std::string> out;
    const std::string* root = panel_root();
    for (const FsEntry& e : fs_list(layouts_dir(root ? *root : std::string())))
        if (!e.dir && e.name.ends_with(".layout")) out.push_back(e.name.substr(0, e.name.size() - 7));
    return out;
}

bool App::layout_save(const std::string& name) {
    if (!layout_name_ok(name)) return notify("A layout's name is a word or a few, with no slash", 1), false;
    const std::string* root = panel_root();
    const std::string dir = layouts_dir(root ? *root : std::string());
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/" + name + ".layout", layout_text(), &err)) return notify("The layout could not be kept: " + err, kError), false;
    notify("Layout \"" + name + "\" kept");
    return true;
}

bool App::layout_restore(const std::string& name) {
    const std::string* root = panel_root();
    std::string text;
    if (!layout_name_ok(name) || !fs_read(layouts_dir(root ? *root : std::string()) + "/" + name + ".layout", &text)) return notify("No layout called \"" + name + "\"", 1), false;
    if (!layout_apply_text(text)) return notify("The layout \"" + name + "\" could not be read", 1), false;
    return true;
}

bool App::layout_delete(const std::string& name) {
    const std::string* root = panel_root();
    if (!layout_name_ok(name)) return false;
    return ::unlink((layouts_dir(root ? *root : std::string()) + "/" + name + ".layout").c_str()) == 0;
}

void App::layout_save_ask() {
    find_choose(kFindInput, "Keep the layout as", {}, [this](const std::string& name) {
        if (!name.empty()) layout_save(name);
    });
}

void App::layout_choose() {
    const std::vector<std::string> names = layout_names();
    if (names.empty()) return notify("No layouts kept for this folder yet (Keep the layout as\xE2\x80\xA6)");
    find_choose_item("Layout", names, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) layout_restore(names[static_cast<size_t>(i)]);
    });
}

void App::layout_delete_choose() {
    const std::vector<std::string> names = layout_names();
    if (names.empty()) return notify("No layouts kept for this folder");
    find_choose_item("Forget the layout", names, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size() && layout_delete(names[static_cast<size_t>(i)])) notify("Forgot the layout \"" + names[static_cast<size_t>(i)] + "\"");
    });
}

// A debug session begun: the layout called "debug" (one kept for the
// folder; else the side panel on its Debug tab), the one before kept; the
// session ended: that one back. layout.debug off: neither.
void App::layout_debug_follow() {
    if (!debug().made()) return;
    const bool on = cfg_.layout_debug && dbg().debug_running();
    if (on == layout_debugging_) return;
    layout_debugging_ = on;
    if (on) {
        layout_before_debug_ = layout_text();
        const std::vector<std::string> names = layout_names();
        if (std::ranges::find(names, std::string("debug")) != names.end()) {
            layout_restore("debug");
        } else {
            bool open = false;
            std::string tab;
            int cols = 0;
            panel_session(&open, &tab, &cols);
            panel_session_set(true, "Debug", cols);
            place_panes(px_w_, px_h_);
        }
    } else if (!layout_before_debug_.empty()) {
        // (The layout before back, but the file and line the session
        // stopped at kept in front: ending the session is no jump away
        // from where it was looked at.)
        std::string path;
        u64 at = 0;
        if (pane_ && pane_ != dock_pane() && pane_->doc && !pane_->doc->ed.path.empty() && !debug().console_doc(*pane_->doc))
            path = pane_->doc->ed.path, at = pane_->doc->ed.cursor();
        layout_apply_text(std::exchange(layout_before_debug_, std::string()));
        if (!path.empty() && open_path(path.c_str()) && pane_->doc && !pane_->doc->loading) {
            pane_->doc->ed.move_to(std::min<u64>(at, pane_->doc->ed.buf.size()), false);
            scroll_to_cursor(true);
        }
    }
    dirty_ = true;
}

BLIT_COMMANDS(Files, 200) {
    cmds.own("Open a folder\xE2\x80\xA6", {key(SDLK_O, kP | kS)}, [this] {
        if (!desktop().native_dialog(kFindFolder)) find_open(kFindFolder);
    });
    cmds.own("Add a folder beside the project\xE2\x80\xA6", {}, [this] { session_folders().add(); });
    cmds.own("Remove a folder added beside the project\xE2\x80\xA6", {}, [this] { session_folders().remove(); });
    cmds.own("Open a folder in a new window\xE2\x80\xA6", {}, [this] { session_folders().window(); });
    // (From a remote project's window too: its folders are this machine's, not the server's.)
    cmds.own("Open a folder on this machine\xE2\x80\xA6", {}, [this] {
        const char* home = std::getenv("HOME");
        find_open(kFindFolder, std::string(home && *home ? home : "/") + "/");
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
    cmds.own("Open the project's private settings (.blit/local.lua)", {}, [this] { local_settings_open(); });
    cmds.own("Keep the layout as\xE2\x80\xA6", {}, [this] { layout_save_ask(); });
    cmds.own("Switch to a layout\xE2\x80\xA6", {}, [this] { layout_choose(); });
    cmds.own("Forget a layout\xE2\x80\xA6", {}, [this] { layout_delete_choose(); });
}

}  // namespace blit
