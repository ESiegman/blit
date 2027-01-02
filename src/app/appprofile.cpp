// Profiling in the editor: the side panel's Profile tab (the program, its
// arguments and folder, recording, the profiles made and those kept beside
// the project, the threads of the one shown), a tab for each profile (a
// flame graph of all its threads or of one, and its functions by their own
// time), and the inline performance labels: at each function that took
// time, and on lines that took much (profile.hpp records and reads).
#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <format>
#include <map>
#include <memory>
#include <unordered_map>

#include <unistd.h>

#include "amount.hpp"
#include "appprofile.hpp"
#include "apppython.hpp"
#include "appcoz.hpp"
#include "builds.hpp"
#include "cxxtext.hpp"
#include "debugger.hpp"
#include "finishedruns.hpp"
#include "json.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "hops.hpp"
#include "luma.hpp"
#include "paths.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "topdown.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "look.hpp"
#include "missing.hpp"
#include "openmp.hpp"
#include "topology.hpp"
#include "profile.hpp"
#include "rapl.hpp"
#include "proflanes.hpp"
#include "profnames.hpp"
#include "profread.hpp"
#include "profwrite.hpp"
#include "pyrun.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"
#include "wake.hpp"
#include "windowshost.hpp"

namespace blit {

namespace {

// A measurement's worker done with its command: whether Stop had ended it;
// its stop source asked to stop either way, which says it is over.
bool measure_ended(std::stop_source& s) {
    const bool stopped = s.stop_requested();
    s.request_stop();
    return stopped;
}

// The frames' tones (Popup::tones): 1-4 the program's own code, 5-6 the
// libraries', 7 the function chosen or under the mouse.
constexpr u32 kOwnTones = 4, kLibTones = 2, kFocusTone = 7;

std::string percent(u64 part, u64 whole) {
    char buf[32];
    const double p = whole ? 100.0 * static_cast<double>(part) / static_cast<double>(whole) : 0;
    std::snprintf(buf, sizeof buf, p >= 10 ? "%.0f%%" : "%.1f%%", p);
    return buf;
}

// A share (0..1) as percent; a change of share in points, signed.
std::string share_text(double f) {
    char buf[32];
    const double p = 100.0 * f;
    std::snprintf(buf, sizeof buf, p >= 10 ? "%.0f%%" : "%.1f%%", p);
    return buf;
}
std::string change_text(double d) {
    char buf[32];
    const double p = 100.0 * d;
    if (std::abs(p) < 0.05) return "0";
    std::snprintf(buf, sizeof buf, std::abs(p) >= 10 ? "%+.0f" : "%+.1f", p);
    std::string s = buf;
    if (s[0] == '-') s.replace(0, 1, "\xE2\x88\x92");  // (a minus sign)
    return s;
}

// An amount of what a profile counts: time ("ns"), bytes, or a count of
// its unit (samples, instructions); signed, a change of one.
std::string amount_text(double w, const std::string& unit, bool sign = false) {
    std::string s;
    const double a = std::abs(w);
    auto three = [&](double v, const char* u) {  // (three figures at most)
        s = (v >= 99.95 ? std::format("{:.0f}", v) : v >= 9.995 ? std::format("{:.1f}", v) : std::format("{:.2f}", v)) + " " + u;
    };
    if (unit == "ns") {
        s = time_text(a);
    } else if (unit == "bytes") {
        s = size_text(static_cast<u64>(a));
    } else if (a >= 1e9) three(a * 1e-9, "G");
    else if (a >= 1e6) three(a * 1e-6, "M");
    else if (a >= 1e4) three(a * 1e-3, "k");
    else s = std::format("{:.0f}", a);
    if (sign) {
        if (std::lround(a) == 0 || s.starts_with("0 ") || s == "0") return "0";
        s.insert(0, w < 0 ? "\xE2\x88\x92" : "+");  // (a minus sign)
    }
    return s;
}

std::string with_commas(u64 n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

std::string clip(std::string_view s, u32 n) { return n ? fit_text(s, n) : std::string(); }

std::string short_path(std::string_view path) { return std::string(path_base(path)); }

// A row that is picked: lit as selected while the panel has the keyboard,
// in the quieter tone of the mouse's while it does not.
void light_row(TextBox& box, u32 row, bool focused) {
    if (focused) return box.select_row(row);
    if (row >= box.rows) return;
    for (u32 c = 0; c < box.cols; ++c) box.cells[static_cast<size_t>(row) * box.cols + c] |= kCellHover;
}

void wake() {
    post_wake(Wake::kProfile);
}

Uint32 tick(void*, SDL_TimerID, Uint32 interval) {  // (while recording: the time it has run, kept current)
    wake();
    return interval;
}

}  // namespace

// A profile's tab: what it shows, and where its parts were drawn.
struct ProfView {
    std::string sum;                // (the tests: its heading's second line as last drawn: samples, seconds, threads)
    std::shared_ptr<Profile> p;     // the tree shown: orig, or (bottom-up) flipped
    std::shared_ptr<Profile> orig;  // the profile, top-down (whose weights the list has)
    std::shared_ptr<Profile> flipped;  // turned over (invert_profile), made when first asked for
    bool bottom_up = false;
    // The function whose every path is merged into one tree (focus_profile;
    // ~0: none), and that tree, which is then what is shown or turned over.
    u32 focus = ~0u;
    std::shared_ptr<Profile> focused;
    // In place of the list of functions: the chosen one's callers and
    // callees (counted in orig, under the thread shown), each with its weight.
    bool relations = false;
    struct Rel {
        u32 func = 0;
        u64 weight = 0;
        u8 kind = 0;  // 0 a heading (func: 1 the callers', 2 the callees'), 1 a caller, 2 a callee
    };
    std::vector<Rel> rel;
    u32 rel_of = ~0u;
    int rel_thread = -2;
    u32 rel_sel = 0, rel_top = 0;
    // Compared with an earlier profile (base): the difference, and the row
    // of its list chosen.
    std::shared_ptr<Profile> base;
    std::shared_ptr<ProfileDiff> diff;      // (the changes listed: those the filter keeps)
    std::shared_ptr<ProfileDiff> diff_all;  // (every one)
    u32 dsel = 0, dtop = 0;
    // The timeline: all of the profile (orig is a stretch of it while one is
    // chosen), the stretch chosen (t0 < 0: none), a drag across it under way;
    // where its lanes are, the thread each is, and the seconds it spans.
    std::shared_ptr<Profile> full;
    double t0 = -1, t1 = -1;
    bool move_end = false;    // Left and Right move the stretch's end, not its start (o: the other)
    bool narrow_due = false;  // (moved by a key: narrowed as it is next drawn, once for a run of them)
    bool tl_drag = false;
    double tl_anchor = 0;
    u32 tl_row = 0, tl_rows = 0, tl_col = 0, tl_cols = 0;
    u32 heap_row = 0;  // the memory lane's row and 1 (0: none)
    ProfLanes lanes;
    double tl_span = 0;
    // Compared: the graph's chosen function follows the change chosen.
    void pick_changed() {
        if (!diff || dsel >= diff->rows.size()) return;
        for (u32 j = 0; j < order.size(); ++j)
            if (order[j] == diff->rows[dsel].func) sel = j;
    }
    double time_at(u32 col) const {
        if (!tl_cols) return 0;
        const double at = (static_cast<double>(col) - static_cast<double>(tl_col) + 0.5) / static_cast<double>(tl_cols);
        return std::clamp(at, 0.0, 1.0) * tl_span;
    }
    std::vector<u16> depth;  // of each node (a thread's root is at 0)
    std::vector<bool> is_root;  // (the roots: of all threads, and of each)
    u16 deepest = 0;
    std::vector<u32> order;  // the functions, the heaviest by their own time first: those the filter keeps
    std::string filter;      // what is typed for their names to have ("": every one is listed)
    size_t unfiltered = 0;   // how many there are without it
    u64 heaviest = 0;        // the most any spent itself, listed or not
    void keep_named() {  // (order just made: the filter's taken out of it)
        unfiltered = order.size();
        heaviest = order.empty() ? 0 : self(order[0]);
        if (!filter.empty()) std::erase_if(order, [&](u32 f) { return !symbol_name_has(p->funcs[f].name, filter); });
    }
    void keep_changed() {  // (the same of what is compared)
        diff = diff_all;
        if (filter.empty() || !diff_all) return;
        diff = std::make_shared<ProfileDiff>(*diff_all);
        std::erase_if(diff->rows, [&](const ProfileDiff::Row& r) { return !symbol_name_has(r.name, filter); });
    }
    u32 chosen() const { return sel < order.size() ? order[sel] : ~0u; }
    // A function chosen in the list. False: it is not in it.
    bool choose(u32 func) {
        const auto it = std::ranges::find(order, func);
        if (it != order.end()) sel = static_cast<u32>(it - order.begin());
        return it != order.end();
    }
    // The thread whose graph it is (-1: all of them): its root, the weight
    // of all it ran, and (one thread's) each function's weight in it.
    int thread = -1;
    u32 root = 0;
    u64 whole = 0;
    std::vector<u64> self_w, total_w;
    u64 self(u32 f) const { return self_w.empty() ? p->funcs[f].self : self_w[f]; }
    u64 total(u32 f) const { return total_w.empty() ? p->funcs[f].total : total_w[f]; }
    std::string root_name() const { return thread < 0 ? std::string("all") : p->by_thread[static_cast<size_t>(thread)].name; }
    bool under_root(u32 n) const {  // (a node of the graph shown)
        while (n != root && !is_root[n]) n = p->nodes[n].parent;
        return n == root;
    }
    u32 zoom = 0;            // the node shown across the whole width
    int hover = -1;          // the node under the mouse
    u32 sel = 0;             // the function chosen in the list (an index into order)
    u32 top = 0;             // the list's first row on show
    u32 shift = 0;           // flame levels scrolled away at the bottom (a deep graph: the frames above them shown)
    // Chosen by the view (the trunk every sample goes through, scrolled
    // away so what it calls is in view) until the wheel scrolls it; again
    // once the graph zooms elsewhere.
    bool shift_auto = true;
    u32 shift_zoom = ~0u;
    u32 levels = 0;  // (the graph's, as last laid out)
    // Its cells, and what they were made from.
    TextBox box;
    u64 key = 0;
    // Where things are, for the mouse.
    int x = 0, y = 0, pad_x = 0, pad_y = 0;
    u32 cols = 0, rows = 0;
    u32 flame_row = 0, flame_rows = 0, list_row = 0, list_rows = 0;
    struct Hit {
        u32 row, c0, c1, node;
        double x0 = 0, x1 = 0;  // (the frame's edges, in cells: as drawn)
    };
    std::vector<Hit> hits;
    // The flame graph's frames as drawn (in the UI's painter, over the
    // cells: App::prof_paint): each frame's row, its edges in cells, its
    // node, what it is (kAncestor above the frame zoomed into, kOwn the
    // program's own code, kLib a library's, kFocus the function chosen;
    // compared, kDiff1 to kDiff5 how it moved), how much of its time is its
    // own (0 to 1: its heat), and its label.
    enum BoxKind : u8 { kAncestor, kOwn, kLib, kFocus, kDiff1, kDiff2, kDiff3, kDiff4, kDiff5 };
    struct Box {
        u32 row;
        double x0, x1;
        u32 node;
        BoxKind kind;
        float heat;
        std::string label;
        bool own = false;  // (the program's: the colour a frame chosen keeps)
    };
    std::vector<Box> boxes;
    // The timeline's lanes and the memory lane as bars: each column's
    // level (0 to 1; below 0: nothing ran), by lane; the memory lane last
    // (heap_levels). And the list's own-time bars: the column they start
    // at and how wide they are (0: none), each row's share of the most.
    std::vector<std::vector<float>> lane_levels;
    std::vector<float> heap_levels;
    u32 lane_col = 0, heap_col = 0;
    u32 bar_col = 0, bar_w = 0;
    std::vector<std::pair<u32, float>> list_bars;  // (row, share)
    // Words drawn in the interface's face over the cells, not in them
    // (the heading, the lanes' names, the crumbs, the list's heading):
    // tone 0 text, 1 muted, 2 accent.
    struct Word {
        u32 row, col;
        std::string text;
        u8 tone;
        bool bold, right;  // (right: its end where the cells' text would end)
    };
    std::vector<Word> words;
};

// The inline performance labels, for each document: made again when its text,
// the profile shown or the font change.
struct ProfileFeature::ProfNotes {
    u64 rev = ~0ull, font = ~0ull;
    const Profile* p = nullptr;
    std::vector<std::pair<u64, std::vector<u32>>> lines;  // line (from 0), cells
    std::vector<char> kinds;                               // 'F' a function's line, 'L' a hot line
    std::vector<u64> hits;                                 // how often each ran, where counted (for the tests)
    // Each line's time, where the profile timed lines (line_profiler's):
    // what the gutter says beside it.
    struct Time {
        u64 line = 0;
        std::string text;
        u32 ink = 0;
    };
    std::vector<Time> times;
    u64 made = 0;  // (counts up each time these are made)
    // The file's lines (line_hashes) when this profile was first shown on
    // it: the labels kept on their lines as the file is edited after,
    // through the changes since (one on a line changed itself goes).
    const Profile* base_p = nullptr;
    std::vector<u64> base;
};

struct ProfileFeature::ProfUi {
    // What the next recording is of.
    std::string program, args, cwd;
    std::vector<std::string> env;  // ("NAME=value": a run configuration's)
    std::string config;            // (its name)
    // (Each set by hand: a run configuration blit chose by itself leaves it.)
    std::string input;  // the file the program reads as its stdin ("": none)
    bool program_given = false, args_given = false, cwd_given = false;
    std::string matlab;            // a MATLAB run configuration's statement (program: its matlab): MATLAB's profiler records it
    u32 frequency = 999;
    bool dwarf = false;
    bool annotate = true;
    // A measurement under way on a worker (perf stat's, the top-down
    // breakdown's, energy's), which Stop ends: asked to stop once it has
    // (or once it has ended of itself), so that it is under way while not.
    std::shared_ptr<std::stop_source> measuring;
    ProfileRequest::Kind kind = ProfileRequest::kTime;  // what it records: time, memory, waiting, allocations, the GPU's
    bool kind_chosen = false;  // (by hand: else a program with the GPU's code is recorded on the GPU, its kernels' trace)
    // Whether the program has HIP's code for the GPU in it, asked on a
    // worker when it changes (-1: not known yet): the GPU's kinds are
    // offered then.
    struct GpuCode {
        std::string program;
        int has = -1;
        // (Its GPU's: what rocprofv3-avail says it cannot do, PC sampling,
        // looked at once the program has the GPU's code; "" it can, or not known.)
        std::string no_samples;
        bool samples_known = false;
    };
    GpuCode gpu_code;
    std::unique_ptr<ProfileJob> job;
    bool finding_python = false;  // (Record pressed, the project's Python still being looked for)
    u64 job_started_ns = 0;  // (for the system's notification when it ends behind another window: job_notify)
    RunHandle run;            // (the recording under way, for Recent runs)
    std::string job_folder;  // where what it records is kept: the project's it was started in
    SDL_TimerID timer = 0;
    std::string error;
    std::vector<std::shared_ptr<Profile>> done;  // the latest first
    std::vector<std::string> done_files;          // and the file each is kept in, beside the project ("": none), as many
    // A profile among them, and where it is kept.
    void add(std::shared_ptr<Profile> p, std::string file) {
        done.insert(done.begin(), std::move(p));
        done_files.insert(done_files.begin(), std::move(file));
        if (done.size() > 20) done.resize(20), done_files.resize(20);
    }
    std::shared_ptr<Profile> shown;               // whose times are in the code
    // The profiles kept for the project (project_state's "profiles"): the
    // folder, its files (the newest first), and what is done with them on
    // threads of their own (listing the folder, writing one, reading one),
    // handed back here.
    struct Kept {
        std::string folder, listed;  // (listed: the folder whose files these are)
        std::vector<std::string> files;
        int busy = 0;  // listings, saves and readings under way
    };
    Kept kept;
    std::string opening;  // a kept one being read
    // The panel: what each row does, and the row chosen.
    enum Act : u8 { kNone, kProgram, kArgs, kInput, kCwd, kRecord, kStop, kDwarf, kAnnotate, kOpen, kOpenKept, kThread, kKind };
    struct Row {
        Act act = kNone;
        u32 index = 0;
    };
    std::vector<Row> rows;
    u32 sel = 0;
    float tones[8][4] = {};  // the frames' colours (Popup::tones)
    float diff_tones[8][4] = {};  // and a comparison's: grown, the same, shrunk
    std::unordered_map<u64, ProfNotes> notes;
    u64 notes_made = 0;
    // Where each document's file is in the profile shown (looked for once, not each frame).
    struct Where {
        std::string raw, full;  // the path the document has, and its full path
        const std::map<u32, ProfileLine>* lines = nullptr;  // the file's lines in the profile shown; none: it has none
        bool known = false;
    };
    std::unordered_map<u64, Where> where;
    std::vector<GridNote> view_notes[kMaxViews];
    ~ProfUi() {
        if (timer) SDL_RemoveTimer(timer);
    }
};

void ProfileFeature::prof_start() { profui_ = std::make_shared<ProfUi>(); }

// A run configuration chosen: what it runs is what is recorded. One blit
// chose by itself (`chosen` false: the folder's default, as its tasks are
// read) leaves a program given by hand as it is.
void ProfileFeature::prof_take(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env, const std::string& matlab, bool chosen, const std::string& config) {
    ProfUi& u = *profui_;
    if (u.program_given && !chosen) return;
    if (chosen) u.program_given = u.args_given = u.cwd_given = false, u.input.clear();
    u.program = program;
    u.matlab = matlab;
    if (!u.args_given) u.args = args;
    if (!u.cwd_given) u.cwd = cwd;
    u.env = env, u.config = config;
    status_.redraw();
}

void ProfileFeature::folder_left(const std::string& was, const std::string& now) {
    debug_.debug_forget(was, now);
    const ProfUi& u = *profui_;
    auto in = [](const std::string& p, const std::string& dir) { return !dir.empty() && (p == dir || p.starts_with(dir + "/")); };
    const std::string& p = u.program.empty() ? u.matlab : u.program;
    if ((in(p, was) || in(u.cwd, was)) && !in(p, now) && !in(u.cwd, now)) prof_take({}, {}, {}, {}, {});
}

std::string ProfileFeature::prof_target() const {
    const ProfUi& u = *profui_;
    std::string out = std::string(path_base(u.program)) + (u.args.empty() ? "" : " " + u.args) + (u.input.empty() ? "" : " < " + short_path(u.input)) + " in " + std::string(path_base(u.cwd));
    for (const std::string& e : u.env) out += " " + e;
    return out;
}

// ---------------------------------------------------------------- recording

namespace {

std::string unoptimised_build(const std::string& program);  // (below: ProfileRequest::check)
const char* kind_word(ProfileRequest::Kind k);                // (below)

// A Python program: a .py, a module (-m NAME), or a script whose first line
// runs Python, as uv's and pip's console scripts in .venv/bin are. (One of
// those was recorded as the interpreter's C frames: xctrace, not Python's
// profilers.)
bool python_program(const std::string& program) {
    if (program.ends_with(".py") || program.starts_with("-m ")) return true;
    if (program.empty() || program.find('/') == std::string::npos || is_remote(program)) return false;  // (another machine's not read: this is asked as the tab is drawn)
    std::string head;
    if (!fs_read(program, &head, 256)) return false;
    return head.starts_with("#!") && head.substr(0, head.find('\n')).find("python") != std::string::npos;
}

// A program built with the sanitizers (its CMake build folder's cache
// says -fsanitize): the same program in a build folder of the project's
// without them, optimized (a preset's release, RelWithDebInfo), when one
// has been built. "" when there is none, or the program is no such build's.
// (Profiles of the template's Debug build were half sanitizer frames.)
std::string unsanitized(const std::string& root, const std::string& program, bool* sanitized) {
    *sanitized = false;
    if (root.empty() || is_remote(root) || !program.starts_with(root + "/")) return {};
    // (its build folder: the nearest folder above it with a CMakeCache.txt)
    std::string dir = parent_of(program), cache;
    while (dir.size() > root.size() && !fs_read(dir + "/CMakeCache.txt", &cache, 4u << 20)) dir = parent_of(dir);
    if (dir.size() <= root.size() || cache.empty()) return {};
    auto sanitizing = [](const std::string& c) { return c.find("-fsanitize=") != std::string::npos; };
    if (!sanitizing(cache)) return {};
    *sanitized = true;
    const std::string rel = program.substr(dir.size());
    std::vector<std::string> dirs;
    for (const FsEntry& e : fs_list(root))
        if (e.dir && (e.name.starts_with("build") || e.name.starts_with("cmake-build") || e.name == "out")) {
            dirs.push_back(root + "/" + e.name);
            for (const FsEntry& in : fs_list(root + "/" + e.name))
                if (in.dir) dirs.push_back(root + "/" + e.name + "/" + in.name);
        }
    for (const std::string& d : dirs) {
        if (d == dir) continue;
        std::string c;
        if (!fs_read(d + "/CMakeCache.txt", &c, 4u << 20) || sanitizing(c)) continue;
        const bool optimized = c.find("CMAKE_BUILD_TYPE:STRING=Release") != std::string::npos || c.find("CMAKE_BUILD_TYPE:STRING=RelWithDebInfo") != std::string::npos ||
                               c.find("CMAKE_BUILD_TYPE:STRING=MinSizeRel") != std::string::npos;
        if (optimized && fs_kind(d + rel) == 1) return d + rel;
    }
    return {};
}

}  // namespace

// (None chosen: the program the folder's build made, if it has made one;
// looked for each time, so that it is never another folder's.)
std::string ProfileFeature::prof_program(bool drawn) {
    const ProfUi& u = *profui_;
    return !u.program.empty() || !u.matlab.empty() ? u.program : drawn ? build_.build_program_seen() : build_.build_program();
}

void ProfileFeature::prof_record(bool built) {
    ProfUi& u = *profui_;
    if (!built && !u.program_given && !u.job) build_.run_config_take();  // (one that names the file in front: that file)
    if (u.program.empty() && u.matlab.empty()) {  // (none chosen: the one the Debug tab has, with its arguments; else the program the folder's build made, if it has made one)
        std::string program, args, cwd;
        build_.debug_target(&program, &args, &cwd);
        if (!program.empty() && !program.starts_with("-m ")) {
            u.program = program;
            if (!u.args_given) u.args = args;
            if (!u.cwd_given) u.cwd = cwd;
        } else {
            u.program = build_.build_program();
        }
    }
    std::string program = u.program;
    if (u.job || u.finding_python || program.empty()) return;
    if (!built && !build_.run_config_trusted()) return;
    if (std::string there; u.matlab.empty() && !prof_input(program, &there)) return;
    if (!built) return build_.build_first("Record", [this] { prof_record(true); });  // (the folder's build first, where it has one)
    // (A sanitizers' build: its optimized twin where the project has built
    // one, else said, as half of what such a profile shows is theirs.)
    if (u.matlab.empty() && !u.program_given) {
        bool sanitized = false;
        if (const std::string twin = unsanitized(workspace_.build_root(), program, &sanitized); !twin.empty()) {
            status_.notify("Profiling " + twin.substr(workspace_.build_root().size() + 1) + ": the optimized build, not the one with the sanitizers");
            program = twin;
        } else if (sanitized) {
            status_.notify("This program is the build with AddressSanitizer: much of its time is the sanitizer's. A release build's program profiles truer (the Build type row, or a preset)", 1);
        }
    }
    ProfileRequest r;
    r.program = program;
    // (None given: the project's folder, as a run there has it, not the
    // program's own: a console script's is .venv/bin, where relative
    // arguments are not.)
    r.cwd = !u.cwd.empty() ? u.cwd : workspace_.build_root();
    r.env = project_env(u.cwd.empty() ? workspace_.build_root() : u.cwd, 0).vars;  // (the project's, then the run configuration's over them)
    r.env.insert(r.env.end(), u.env.begin(), u.env.end());
    r.frequency = u.frequency;
    r.dwarf = u.dwarf;
    r.kind = u.kind;
    // (A MATLAB run configuration: MATLAB's profiler, around its statement.)
    if (!u.matlab.empty()) {
        r.matlab = u.matlab;
        r.reader = read_profile_file;
    }
    // (A Python program: its Python's profilers, with the project's Python.)
    if (python_program(program)) {
        const std::string dir = !u.cwd.empty() ? u.cwd : !workspace_.build_root().empty() ? workspace_.build_root() : program.starts_with("-m ") ? workspace_.build_root() : parent_of(program);
        const std::optional<PyFound> py = python_.python_known(dir);
        if (!py) {  // (still being looked for: recorded once it is known, not with whichever Python the PATH has)
            u.finding_python = true;
            return python_.python_when(dir, [this] {
                profui_->finding_python = false;
                prof_record(true);
            });
        }
        r.python = !py->command.empty() ? py->command : "python3";
        r.reader = read_profile_file;
        // (The runner blit measures its lines, waits and objects with, and
        // the folder whose files are the project's; its trace is kept beside
        // the project, where that is on its machine.)
        r.python_helper = pyrun_helper();
        std::string host, there, rh, root, kh, kept;
        const bool remote = split_remote(program, &host, &there);
        const std::string top = workspace_.build_root().empty() ? dir : workspace_.build_root();
        if (split_remote(top, &rh, &root) == remote && rh == host) r.python_root = remote ? root : top;
        if (const std::string folder = prof_kept_folder(); r.kind == ProfileRequest::kPyTrace && !folder.empty() && split_remote(folder, &kh, &kept) == remote && kh == host) r.keep = (remote ? kept : folder) + "/trace";
    }
    if (r.gpu()) {
        // The GPU's tools as init.lua has them for that machine, and the
        // results kept beside the project where it is on that machine.
        std::string host, there, kh, kthere;
        const bool remote = split_remote(program, &host, &there);
        r.engines = perf_.script_gpu_engines(remote ? host : "here");
        r.reader = read_profile_file;
        const std::string kept = prof_kept_folder();
        const bool kremote = split_remote(kept, &kh, &kthere);
        if (!kept.empty() && kremote == remote && kh == host) r.keep = (kremote ? kthere : kept) + "/gpu";
    }
    r.args = command_words(u.args);
    r.input = u.input;
    u.error.clear();
    u.job_folder = prof_kept_folder();
    r.check = unoptimised_build;
    u.job = std::make_unique<ProfileJob>(std::move(r), wake);
    u.job_started_ns = now_ns();
    job_listed();
    if (!u.timer) u.timer = SDL_AddTimer(250, tick, nullptr);
    perf_.profile_changed();
    status_.redraw();
}

// "Attach the profiler to a running program…": one of the user's processes
// here, recorded from now until Stop Recording (or until it ends), its time,
// memory or waiting as the Profile tab says (its time where that says
// allocations or the GPU, which are recorded only from a program's start).
void ProfileFeature::prof_attach_pick() {
    if (profui_->job) return status_.notify("A recording is under way: stop it first");
    // (Listed on a worker: ps through a login shell, on the folder's machine.)
    tasks_.job([this, dir = workspace_.default_workdir()](std::stop_token) -> std::function<void()> {
        std::vector<std::pair<std::string, i64>> procs;
        const bool ok = user_processes(dir, &procs);
        return [this, ok, procs = std::move(procs)] {
            if (!ok) return status_.notify("Cannot list the processes");
            std::vector<std::string> items;
            for (const auto& [text, pid] : procs) items.push_back(text);
            status_.choose("Profile", std::move(items), [this, procs](int i) {
                if (i < 0 || static_cast<size_t>(i) >= procs.size()) return;
                const std::string& text = procs[static_cast<size_t>(i)].first;
                prof_attach(procs[static_cast<size_t>(i)].second, text.substr(text.rfind("  ") + 2));
            });
        };
    });
}

// A Python program measured one way (kind_word's): the Profile tab's, or
// the file in front where that is one and the tab's is not.
void ProfileFeature::prof_python(const std::string& kind) {
    if (profui_->job) return status_.notify("A recording is under way: stop it first");
    if (!python_program(prof_program())) {
        const Doc* d = docs_.front_doc();
        if (!d || !d->ed.path.ends_with(".py")) return status_.notify("Open the Python program, or choose it in the Profile tab", 1);
        prof_set("program", d->ed.path);
        profui_->args.clear();
        profui_->cwd.clear();
        profui_->env.clear();
    }
    prof_set("kind", kind);
    perf_.panel_show_profile();
    prof_record();
}

void ProfileFeature::prof_attach(i64 pid, const std::string& name) {
    ProfUi& u = *profui_;
    if (u.job || pid <= 0) return;
    perf_.panel_show_profile();
    ProfileRequest r;
    r.program = name;
    r.pid = pid;
    r.frequency = u.frequency;
    r.dwarf = u.dwarf;
    r.kind = u.kind == ProfileRequest::kMemory || u.kind == ProfileRequest::kWaiting ? u.kind : ProfileRequest::kTime;
    u.error.clear();
    u.job_folder = prof_kept_folder();
    r.check = unoptimised_build;
    u.job = std::make_unique<ProfileJob>(std::move(r), wake);
    u.job_started_ns = now_ns();
    job_listed();
    if (!u.timer) u.timer = SDL_AddTimer(250, tick, nullptr);
    perf_.profile_changed();
    status_.redraw();
}

// "Count the Profile tab's program's events (perf stat)": the program run
// once under `perf stat -j` where it is (Linux's; a Mac has no perf), its
// counts and perf's metrics of them a table.
// "Show the function's instructions with their costs" (I in the Profile
// tab): the function chosen in its list disassembled from its program (nm
// says where it is, objdump disassembles it with its source lines), each
// instruction with its share of what the function's own samples were on.
void ProfileFeature::prof_insns() {
    if (!docs_.front_doc()->prof) return status_.notify("Open a profile first: the function chosen in its list is the one shown");
    const ProfView& v = *docs_.front_doc()->prof;
    const Profile& whole = v.full ? *v.full : *v.orig;
    const u32 func = v.sel < v.order.size() ? v.order[v.sel] : ~0u;
    if (func == ~0u || func >= whole.funcs.size()) return status_.notify("Choose a function in the list first");
    const ProfileFunc& f = whole.funcs[func];
    const auto costs = whole.insns.find(func);
    if (costs == whole.insns.end() || costs->second.empty())
        return status_.notify(whole.insn_base.empty() ? "This profile has no instructions' places (perf's symoff, or xctrace's addresses, give them)" : "No samples were in " + f.name + "'s own code", 1);
    if (!whole.host.empty()) return status_.notify("A profile from another machine: its program is there", 1);
    if (f.module.empty() || fs_kind(f.module) != 1) return status_.notify("Cannot find " + f.name + "'s program, " + f.module, 1);
    const std::string module = f.module, name = f.name, unit = whole.unit, dir = workspace_.default_workdir();
    const bool image = whole.insn_base == "image";
    std::map<u64, u64> by = costs->second;
    status_.notify("Disassembling " + name + "\xE2\x80\xA6");
    tasks_.job([=, this](std::stop_token) -> std::function<void()> {
        std::string nm, why;
        if (!fs_run(dir, "nm -n -C " + sh_word(module), &nm, 60000)) return [this, module] { status_.notify("nm could not read " + module, 1); };
        u64 start = 0, end = 0;
        if (!nm_symbol(nm, name, &start, &end)) return [this, name] { status_.notify("nm does not know " + name + " (a stripped program?)", 1); };
        u64 text = 0;
        if (image) {
            std::string otool;
            if (fs_run(dir, "otool -l " + sh_word(module), &otool, 30000)) text = otool_text_vmaddr(otool);
        }
        std::string dis;
        const std::string cmd = std::format("objdump -d -l -C --no-show-raw-insn --start-address=0x{:x} --stop-address=0x{:x} ", start, end) + sh_word(module);
        if (!fs_run(dir, cmd, &dis, 60000) || dis.empty()) return [this] { status_.notify("objdump could not disassemble it", 1); };
        u64 matched = 0, own = 0;
        for (const auto& [at, w] : by) own += w;
        const std::string body = annotate_insns(dis, by, image, text, unit, &matched);
        std::string head = name + " in " + module + ": what each of its instructions cost";
        if (matched < own) head += std::format(" ({:.0f}% of its samples were on these)", 100.0 * static_cast<double>(matched) / static_cast<double>(own ? own : 1));
        std::string safe = name.substr(0, name.find('('));
        for (char& c : safe)
            if (c == '/' || c == ':' || c == ' ' || c == '<' || c == '>') c = '_';
        const std::string file = cache_dir() + "/instructions/" + safe + ".txt";
        std::string err;
        if (!fs_mkdirs(parent_of(file), &err) || !fs_write(file, head + "\n\n" + body, &err)) return [this, err] { status_.notify("Cannot write the instructions: " + err, 1); };
        return [this, file] { docs_.open_file(file.c_str()); };
    });
}

std::string MeasureRun::command() const {
    std::string s = env.empty() ? std::string() : "env ";
    for (const std::string& e : env) s += sh_word(e) + " ";
    return s + sh_word(there);
}

bool ProfileFeature::prof_input(const std::string& program, std::string* there) {
    const std::string& input = profui_->input;
    there->clear();
    if (input.empty()) return true;
    std::string host, on, ignore, file = input;
    const bool remote = split_remote(program, &host, &ignore), far = split_remote(input, &on, &file);
    if (remote != far || host != on) return status_.notify("The input file has to be on the program's own machine: " + tilde_path(input), 1), false;
    if (!far && (fs_kind(file) != 1 || ::access(file.c_str(), R_OK) != 0)) return status_.notify("Cannot read the input file " + tilde_path(input), 1), false;
    *there = file;
    return true;
}

bool ProfileFeature::measure_run(MeasureRun* r) {
    const ProfUi& u = *profui_;
    r->program = prof_program();
    if (r->program.empty()) return status_.notify("Choose what the Profile tab runs first"), false;
    if (!build_.run_config_trusted()) return false;
    r->there = r->program;
    const bool remote = split_remote(r->program, &r->host, &r->there);
    r->name = r->there.substr(r->there.find_last_of('/') + 1);
    r->args = sh_join(command_words(u.args));  // (the words Record gives it, for sh)
    std::string input;
    if (!prof_input(r->program, &input)) return false;
    if (!input.empty()) r->reads = true, r->args += (r->args.empty() ? "< " : " < ") + sh_word(input);
    r->env = u.env;
    r->dir = u.cwd.empty() ? (remote ? std::string() : parent_of(r->program)) : u.cwd;
    if (remote && !is_remote(r->dir)) r->dir = remote_prefix(r->host) + (r->dir.empty() ? parent_of(r->there) : r->dir);
    return true;
}

void ProfileFeature::measure(const std::string& doing, const std::string& what, const MeasureRun& run, const std::shared_ptr<MeasureKept>& kept, std::function<std::function<void()>(std::stop_token)> work) {
    // (One at a time: two would share the CPU's counters, and Stop would end the later one only.)
    if (profui_->measuring && !profui_->measuring->stop_requested()) return status_.notify("Something is being measured already: Stop in the Profile tab ends it", 1);
    status_.notify(doing);
    auto measuring = std::make_shared<std::stop_source>();
    profui_->measuring = measuring;
    perf_.profile_changed();
    FeedRun feed;
    feed.kind = "profile", feed.maker = kept->maker, feed.name = run.name + ", " + kept->name, feed.dir = run.dir;
    feed.cmd = sh_word(run.there) + (run.args.empty() ? "" : " " + run.args);
    feed.ask = "{" + target_kept(run.program) + kept->more + "}";
    const std::string root = workspace_.build_root();
    const RunHandle listed = finished_runs().begin(root.empty() ? run.dir : root, std::move(feed));
    tasks_.job([this, what, measuring, kept, listed, work = std::move(work)](std::stop_token quit) -> std::function<void()> {
        std::stop_callback ends(quit, [measuring] { measuring->request_stop(); });  // (blit quitting: stopped too)
        std::function<void()> then = work(measuring->get_token());
        return [this, what, kept, listed, stopped = measure_ended(*measuring), then = std::move(then)] {
            FeedRun& r = listed->run;
            r.stopped = stopped, r.status = stopped ? -1 : kept->failed ? 1 : 0;
            if (!stopped) {
                r.summary = kept->summary, r.log = kept->log;
                if (!kept->file.empty()) listed->results.push_back({kept->file, {}, kept->text, {}});
            }
            finished_runs().end(listed);
            if (stopped) status_.notify("Stopped " + what);
            else if (then) then();
        };
    });
}

void ProfileFeature::prof_stat() {
    MeasureRun r;
    if (!measure_run(&r)) return;
#if defined(__APPLE__)
    if (r.host.empty()) return status_.notify("perf stat is Linux's: a Mac has no perf (Instruments' counters are its own)");
#endif
    std::string cmd = "f=$(mktemp) && perf stat -j -o \"$f\" -- " + sh_word(r.there);
    if (!r.args.empty()) cmd += " " + r.args;
    cmd += " >/dev/null 2>&1; cat \"$f\"; rm -f \"$f\"";
    const auto kept = std::make_shared<MeasureKept>(MeasureKept{.maker = "stat", .name = "perf stat"});
    measure("Counting " + r.name + "'s events (perf stat)\xE2\x80\xA6", "counting " + r.name + "'s events", r, kept, [this, kept, cmd, dir = r.dir, name = r.name, host = r.host](std::stop_token stop) -> std::function<void()> {
        std::string out;
        fs_run(dir, cmd, &out, 600'000, stop);
        if (stop.stop_requested()) return {};
        const std::string tsv = perf_stat_tsv(out);
        if (tsv.empty()) {
            const std::string why = out.find("not found") != std::string::npos || out.empty() ? not_installed("perf", host) + ", or it counted nothing" : out.substr(0, out.find('\n'));
            kept->no(why);
            return [this, why] { status_.notify("perf stat: " + why); };
        }
        const auto events = std::ranges::count(tsv, '\n') - 1;  // (after the row of its columns' names)
        kept->summary = std::to_string(events) + (events == 1 ? " event counted" : " events counted");
        kept->file = "events.tsv", kept->text = kept->log = tsv;
        const std::string folder = cache_dir() + "/perf-stat";
        std::string err;
        (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
        const std::string path = folder + "/" + name + " perf stat.tsv";
        if (!fs_write(path, tsv, &err)) return [this, err] { status_.notify("perf stat: " + err); };
        return [this, path] { views_.open_table_file(path); };
    });
}

// "Show where the Profile tab's program's pipeline slots go (top-down)":
// the program run once under `perf stat -M` with the CPU's own top-down
// groups (AMD's PipelineL1 and PipelineL2 on Zen 4 and 5; Intel's
// TopdownL1 and TopdownL2), its shares a tree in a tab (topdown.hpp).
void ProfileFeature::prof_topdown() {
    MeasureRun r;
    if (!measure_run(&r)) return;
#if defined(__APPLE__)
    if (r.host.empty()) return status_.notify("The top-down breakdown is perf's, Linux's: a Mac has no perf (Instruments' CPU Counters template is its own)");
#endif
    const std::string cmd = topdown_script(sh_word(r.there), r.args);
    const auto kept = std::make_shared<MeasureKept>(MeasureKept{.maker = "topdown", .name = "top-down"});
    measure("Running " + r.name + " under perf stat for its top-down breakdown\xE2\x80\xA6", "the top-down breakdown of " + r.name, r, kept, [this, kept, cmd, dir = r.dir, name = r.name, host = r.host](std::stop_token stop) -> std::function<void()> {
        std::string out;
        fs_run(dir, cmd, &out, 600'000, stop);
        if (stop.stop_requested()) return {};
        const std::string where = host.empty() ? std::string("this machine") : host;
        kept->no(out.empty() ? "perf said nothing on " + where : out);  // (until it is read)
        if (out.starts_with("blit: no perf")) return [this, host] { status_.notify("Top-down: " + not_installed("perf", host), 1); };
        if (out.find("blit: no top-down metrics") != std::string::npos)
            return [this, where] { status_.notify("perf on " + where + " has no top-down metrics for its CPU (PipelineL1 on AMD Zen 4 and later, TopdownL1 on Intel)", 1); };
        const std::vector<TopdownShare> shares = topdown_read(out);
        if (shares.empty()) {
            const std::string said = topdown_said(out);
            return [this, where, said] { status_.notify("Top-down: perf on " + where + " counted none of its metrics" + (said.empty() ? "" : ": " + said), 1); };
        }
        std::string groups;
        if (const size_t g = out.find("blit: groups "); g != std::string::npos) groups = out.substr(g + 13, out.find('\n', g) - g - 13);
        std::string text = name + ": where its pipeline slots went (perf stat -M " + groups + ")\n\n";
        for (const std::string& l : topdown_lines(shares)) text += l + "\n";
        text += "\nBackend bound: slots that could not issue because the core was waiting, on memory (loads, caches) or on its own units.\n"
                "Frontend bound: slots with no instruction to issue (instruction fetch, decode). Bad speculation: work thrown away\n"
                "(mispredicted branches, pipeline restarts). Retiring: useful work. The counters are shared between groups in turns,\n"
                "so each share is a sample of the run.\n";
        const std::string summary = topdown_summary(shares);
        kept->failed = false, kept->summary = summary, kept->file = "top-down.txt", kept->text = kept->log = text;
        const std::string folder = cache_dir() + "/topdown";
        std::string err;
        (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
        const std::string path = folder + "/" + name + " top-down.txt";
        if (!fs_write(path, text, &err)) return [this, err] { status_.notify("Top-down: " + err, 1); };
        return [this, path, name, summary] {
            docs_.open_file(path.c_str());
            status_.notify(name + ": " + summary);
        };
    });
}

// "Show the profile's OpenMP regions": the profile in front's parallel
// regions, each thread's work and waiting in each (openmp.hpp), as text in
// a tab of its own.
void ProfileFeature::prof_openmp() {
    // (The profile in front, else the one open last: not only from its tab.)
    const Doc* pd = docs_.front_doc() && docs_.front_doc()->prof ? docs_.front_doc() : nullptr;
    if (!pd)
        layout_.each_tab([&](Doc& d, bool) {
            if (d.prof && (!pd || d.id > pd->id)) pd = &d;
        });
    if (!pd) return status_.notify("Open a CPU profile first (Record a profile of the Profile tab's program)");
    const ProfView& v = *pd->prof;
    const Profile& whole = v.full ? *v.full : *v.orig;
    const OmpReport r = openmp_report(whole);
    if (r.runtime.empty()) return status_.notify("No OpenMP in this profile: no parallel region's function and no OpenMP runtime (built with -fopenmp?)", 1);
    std::string text = openmp_text(r, whole);
    // (An atomic or a critical section the threads fight over is spent in
    // the region's own code, spinning in the CPU, so it counts as work: said
    // where its source has one and the region seemed to wait for nothing.)
    for (const OmpRegion& g : r.regions) {
        if (g.file.empty() || is_remote(g.file) || g.work == 0 || g.wait * 10 > g.work + g.wait) continue;
        std::string src;
        if (!fs_read(g.file, &src, 8u << 20)) continue;
        u32 n = 0, found = 0;
        std::string what;
        for (size_t at = 0; at < src.size() && !found;) {
            const size_t nl = std::min(src.find('\n', at), src.size());
            const std::string_view l(src.data() + at, nl - at);
            ++n;
            if (n + 3 >= g.line && n <= g.line + 300) {
                if (l.find("omp atomic") != std::string_view::npos) found = n, what = "#pragma omp atomic";
                else if (l.find("omp critical") != std::string_view::npos) found = n, what = "#pragma omp critical";
                else if (l.find("omp_set_lock") != std::string_view::npos) found = n, what = "omp_set_lock";
                else if (l.find("std::atomic") != std::string_view::npos || l.find("fetch_add") != std::string_view::npos) found = n, what = "an atomic";
            }
            at = nl + 1;
        }
        if (!found) continue;
        text += "\nContention? " + g.name + " has " + what + " at " + g.file.substr(g.file.rfind('/') + 1) + ":" + std::to_string(found) +
                ". Threads waiting on it spin in the region's own code, so that time counts as work here, not waiting. If the region gets slower with more threads, "
                "give each thread its own copy (reduction(+:x), or a per-thread sum added once at the end).\n";
    }
    const std::string folder = cache_dir() + "/openmp";
    std::string err;
    (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
    std::string name = whole.program.substr(whole.program.find_last_of('/') + 1);
    for (char& c : name)
        if (c == ' ') c = '_';
    const std::string path = folder + "/" + (name.empty() ? std::string("profile") : name) + " OpenMP.txt";
    if (!fs_write(path, text, &err)) return status_.notify("OpenMP: " + err, 1);
    const std::string summary = openmp_summary(r);
    docs_.open_file(path.c_str());
    status_.notify(summary);
}

// "Show the CPU topology": the machine's packages, its groups of cores
// that share a last-level cache, each core's threads and caches, its NUMA
// nodes (topology.hpp), as text in a tab; with a CPU profile in front, the
// machine it was recorded on, and where each of its threads ran.
void ProfileFeature::cpu_topology() {
    std::shared_ptr<Profile> prof;
    if (docs_.front_doc()->prof) {
        const ProfView& v = *docs_.front_doc()->prof;
        prof = std::make_shared<Profile>(v.full ? *v.full : *v.orig);
    }
    std::string dir = prof ? (prof->host.empty() ? std::string() : remote_prefix(prof->host) + "/") : workspace_.default_workdir();
    if (dir.empty()) dir = "/";
    std::string host, rest;
    const std::string where = split_remote(dir, &host, &rest) ? host : std::string("this machine");
    status_.notify("Reading " + where + "'s CPUs\xE2\x80\xA6");
    tasks_.job([this, dir, where, prof](std::stop_token) -> std::function<void()> {
        std::string out;
        if (windows_system(remote_system(dir))) return [this, where] { status_.notify("blit does not read the CPU topology of a Windows machine: " + where, 1); };
        fs_run(dir, topology_command(), &out, 30'000);
        Topology t;
        std::string why;
        if (!topology_read(out, &t, &why)) return [this, why, where] { status_.notify("CPU topology of " + where + ": " + why, 1); };
        const std::string text = topology_text(t, prof.get()), summary = topology_summary(t);
        const std::string folder = cache_dir() + "/topology";
        std::string err;
        (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
        std::string name = where;
        for (char& c : name)
            if (c == ' ' || c == '/') c = '_';
        const std::string path = folder + "/" + name + " CPUs.txt";
        if (!fs_write(path, text, &err)) return [this, err] { status_.notify("CPU topology: " + err, 1); };
        return [this, path, summary, where] {
            docs_.open_file(path.c_str());
            status_.notify(where + ": " + summary);
        };
    });
}

// The recording just begun, on the list of running jobs until it is read.
void ProfileFeature::job_listed() {
    const ProfileRequest& r = profui_->job->request();
    std::string host, there;
    if (!split_remote(r.program, &host, &there)) host.clear();
    running_jobs().begin({.name = "Profile of " + std::string(path_base(r.program)), .kind = "recording", .machine = host, .key = "profile", .progress = [this] { return profui_->job ? profui_->job->status() : std::string(); }, .live = [this] { return profui_ && profui_->job; }, .stop = [this] { prof_stop(); }, .waits = {"profile"}});
    // (What it takes to record it again: nothing does a process that was running already.)
    FeedRun run;
    run.kind = run.maker = "profile", run.dir = r.cwd.empty() ? parent_of(r.program) : r.cwd;
    run.name = std::string(path_base(r.program)) + ", " + kind_word(r.kind);
    if (r.pid > 0) {
        run.cmd = r.program + " (process " + std::to_string(r.pid) + ")";
    } else {
        const ProfUi& u = *profui_;
        run.cmd = r.matlab.empty() ? sh_word(there.empty() ? r.program : there) + (u.args.empty() ? "" : " " + u.args) : r.matlab;
        run.ask = "{" + target_kept(r.program) + ",\"kind\":" + json::quoted(kind_word(r.kind)) + ",\"dwarf\":" + (u.dwarf ? "true" : "false") + ",\"frequency\":" + std::to_string(u.frequency) + "}";
    }
    const std::string root = workspace_.build_root();
    profui_->run = finished_runs().begin(root.empty() ? run.dir : root, std::move(run));
}

std::string ProfileFeature::target_kept(const std::string& program) const {
    const ProfUi& u = *profui_;
    return "\"v\":1,\"program\":" + json::quoted(program) + ",\"args\":" + json::quoted(u.args) + ",\"cwd\":" + json::quoted(u.cwd) + ",\"input\":" + json::quoted(u.input) + ",\"matlab\":" + json::quoted(u.matlab) + "," +
           kept_env_json(kept_env(u.config, u.env));
}

bool ProfileFeature::target_again(const FeedRun& r) {
    ProfUi& u = *profui_;
    json::Doc doc;
    if (!doc.parse(r.ask) || doc.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was made was kept by another blit: start it from the Profile tab", 1), false;
    const json::Value ask = doc.root();
    const KeptEnv had = kept_env_read(r.ask);
    std::vector<std::string> now;
    std::string said;
    const std::vector<BuildTask> tasks = had.vars.empty() ? std::vector<BuildTask>() : build_.build_tasks();
    const bool whole = kept_env_now(had, kept_env_of(tasks, had), &now, &said);
    if (!said.empty()) status_.notify((whole ? r.name + ": " : r.name + " cannot be run again as it was: ") + said, whole ? 0 : 1);
    if (!whole) return false;
    u.program = ask["program"].str(), u.args = ask["args"].str(), u.cwd = ask["cwd"].str(), u.input = ask["input"].str(), u.matlab = ask["matlab"].str();
    u.program_given = u.args_given = u.cwd_given = true;
    u.env = std::move(now), u.config = had.config;
    perf_.panel_show_profile();
    return true;
}

void ProfileFeature::job_kept(int status, const std::string& summary, const std::string& log, std::vector<RunResult> files) {
    const RunHandle run = std::exchange(profui_->run, nullptr);
    if (!run) return;
    run->run.status = status, run->run.summary = summary, run->run.log = log, run->results = std::move(files);
    finished_runs().end(run);
}

void ProfileFeature::runs_listed() {
    finished_runs().maker("profile", {.again = [this](const FeedRun& r) { rerun(r); },
                                      .open = [this](const FeedRun&, const RunFile& f) {
                                          if (f.name == "counters.db") return views_.open_table_file(f.path);
                                          if (f.name == "calls.json") return trace_open(f.path);
                                          if (f.name.ends_with(".md")) return (void)panels_.open_report(f.path, nullptr);
                                          prof_open_kept(f.path);
                                      }});
    // (The Profile tab set to what was measured, and the measurement made again.)
    const auto measured = [this](const char* maker, void (ProfileFeature::*again)(), void (*open)(ProfileFeature&, const std::string&)) {
        finished_runs().maker(maker, {.again = [this, again](const FeedRun& r) {
                                          if (target_again(r)) (this->*again)();
                                      },
                                      .open = [this, open](const FeedRun&, const RunFile& f) { open(*this, f.path); }});
    };
    measured("stat", &ProfileFeature::prof_stat, [](ProfileFeature& p, const std::string& path) { p.views_.open_table_file(path); });
    measured("topdown", &ProfileFeature::prof_topdown, [](ProfileFeature& p, const std::string& path) { p.docs_.open_file(path.c_str()); });
    measured("energy", &ProfileFeature::prof_energy, [](ProfileFeature& p, const std::string& path) { p.panels_.open_report(path, nullptr); });
}

// A kept profile's program recorded again as it was: the Profile tab is
// then set to it, as it is to what was recorded last.
void ProfileFeature::rerun(const FeedRun& r) {
    ProfUi& u = *profui_;
    if (u.job || u.finding_python) return status_.notify("A recording is under way: Stop in the Profile tab ends it", 1);
    json::Doc doc;
    if (!target_again(r) || !doc.parse(r.ask)) return;
    const json::Value ask = doc.root();
    u.kind_chosen = true;
    u.dwarf = ask["dwarf"].boolean(), u.frequency = static_cast<u32>(std::clamp<i64>(ask["frequency"].integer(), 1, 100'000));
    for (u8 k = 0; k < ProfileRequest::kKinds; ++k)
        if (ask["kind"].str() == kind_word(static_cast<ProfileRequest::Kind>(k))) u.kind = static_cast<ProfileRequest::Kind>(k);
    prof_record(false);
}

void ProfileFeature::prof_stop() {
    if (profui_->job) profui_->job->stop();
    if (profui_->measuring) profui_->measuring->request_stop(), profui_->measuring = nullptr;  // (a measurement under way: ended)
}

namespace {

// A profile's file's name: the program, and when it was kept.
std::string kept_name(const Profile& p) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&now, &local);
    char when[40];
    std::strftime(when, sizeof when, "%Y-%m-%d-%H%M%S", &local);
    std::string prog = short_path(p.program);
    for (char& c : prog)
        if (c == ' ' || c == '/') c = '_';
    return prog + (p.kind == "time" || p.kind.empty() ? "" : "-" + p.kind) + "-" + when + ".blitprofile";
}

// A frame's name where there is little room: without its scopes. A Python
// module's stays whole ("importlib.util": "util" alone is another module).
std::string short_name(const Profile& p, const ProfileFunc& f) { return p.kind == "imports" ? f.name : prof_short_name(f.name); }

// What a profile is of, as its tab and the panel say it ("Profile" for
// time on the CPU).
std::string kind_title(const Profile& p) {
    return p.kind == "memory" ? "Memory" : p.kind == "waiting" ? "Waiting" : p.kind == "allocations" ? "Allocations" : p.kind == "held" ? "Held at the end" : p.kind == "heap" ? "Heap" : p.kind == "build" ? "Build time" : p.kind == "imports" ? "Import time" : p.kind == "gpu" ? "GPU time" : p.kind == "gpusamples" ? "GPU samples" : p.kind == "trace" ? "Trace range" : p.kind == "gpucycles" ? "GPU cycles" : "Profile";
}

// What the Record row says the next recording is of, and the tests' word for it.
const char* kind_name(ProfileRequest::Kind k) {
    constexpr const char* kNames[] = {"Time on the CPU", "Memory first touched", "Time waiting", "Every allocation", "GPU trace", "GPU PC samples", "GPU counters", "Time of each line", "Every call, on a timeline", "Objects kept, and cycles"};
    return kNames[k];
}

// What can be recorded of a Python program, in the order it is offered.
constexpr ProfileRequest::Kind kPythonKinds[] = {ProfileRequest::kTime, ProfileRequest::kPyLines, ProfileRequest::kWaiting, ProfileRequest::kPyTrace, ProfileRequest::kMemory, ProfileRequest::kPyObjects};

// (Their names there: memory is memray's, waiting the interpreter lock's.)
const char* python_kind_name(ProfileRequest::Kind k) { return k == ProfileRequest::kMemory ? "Memory at its peak" : k == ProfileRequest::kWaiting ? "Time waiting, and the interpreter lock" : kind_name(k); }

std::vector<std::string> python_kind_items(ProfileRequest::Kind chosen) {
    std::vector<std::string> items;
    for (const ProfileRequest::Kind k : kPythonKinds) items.push_back(std::string(python_kind_name(k)) + (k == chosen ? "  (chosen)" : ""));
    return items;
}

size_t python_kind_at(ProfileRequest::Kind k) { return static_cast<size_t>(std::ranges::find(kPythonKinds, k) - std::begin(kPythonKinds)); }

// The kinds a Record row offers, the one chosen marked.
std::vector<std::string> kind_items(int n, int chosen, const std::string& no_samples = {}) {
    std::vector<std::string> items;
    for (int k = 0; k < n; ++k)
        items.push_back(std::string(kind_name(static_cast<ProfileRequest::Kind>(k))) + (chosen == k ? "  (chosen)" : "") +
                        (k == ProfileRequest::kGpuSamples && !no_samples.empty() ? "  (not on this GPU: " + no_samples + ")" : ""));
    return items;
}

// Whether the GPU there can sample its PCs, as rocprofv3-avail lists what
// it can (ROCm 6.4 and later): "" where it can, or that is not known (no
// rocprofv3-avail); else why not, its own words.
std::string gpu_no_samples(const std::string& program) {
    std::string host, there = program;
    const bool remote = split_remote(program, &host, &there);
    const size_t slash = there.rfind('/');
    const std::string dir = (remote ? remote_prefix(host) : std::string()) + (slash == std::string::npos || slash == 0 ? std::string("/") : there.substr(0, slash));
    std::string out;
    fs_run(dir, "PATH=\"$PATH:/opt/rocm/bin\"; command -v rocprofv3-avail >/dev/null 2>&1 || { echo blit-none; exit 0; }; rocprofv3-avail info --pc-sampling 2>&1; exit 0", &out, 30'000);
    if (out.empty() || out.find("blit-none") != std::string::npos) return {};
    std::string low = out;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.find("stochastic") != std::string::npos || low.find("host_trap") != std::string::npos || low.find("host trap") != std::string::npos) return {};
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    std::string why = out.substr(out.rfind('\n') == std::string::npos ? 0 : out.rfind('\n') + 1);
    if (const size_t at = why.find("] "); at != std::string::npos) why = why.substr(at + 2);  // (glog's "E1201 18:41:27.62 ... tool.cpp:2508] ")
    return why.empty() || why.size() > 120 ? std::string("rocprofv3-avail lists no PC sampling") : why;
}

const char* kind_word(ProfileRequest::Kind k) {
    constexpr const char* kWords[] = {"time", "memory", "waiting", "allocations", "gputrace", "gpusamples", "gpucounters", "lines", "calls", "objects"};
    return kWords[k];
}

// The time a kept profile's name says it was kept, to sort them by ("2026-11-16-230501").
std::string kept_when(const std::string& name) {
    const size_t dot = name.rfind('.');
    return dot != std::string::npos && dot >= 17 ? name.substr(dot - 17, 17) : name;
}

// A kept profile's name as the panel shows it: the program (and what it measured), and when.
std::string kept_shown(const std::string& name) {
    const std::string when = kept_when(name);
    std::string prog = name.substr(0, std::min(name.size(), name.size() > when.size() + 13 ? name.size() - when.size() - 13 : name.size()));
    if (when.size() == 17) return prog + "  " + when.substr(0, 10) + " " + when.substr(11, 2) + ":" + when.substr(13, 2) + ":" + when.substr(15, 2);
    return name;
}

// A program built without optimisation, said ("" if it is not, or that is
// not known): a CMake build folder's CMAKE_BUILD_TYPE above it (Debug, or
// none, which is no optimisation either), else GCC's own record of the
// options a file was compiled with (DW_AT_producer, "GNU C17 ... -O0 -g";
// GCC with no -O at all optimises nothing).
std::string unoptimised_build(const std::string& program) {
    if (program.empty() || is_remote(program) || program.ends_with(".py") || program.ends_with(".m")) return {};
    const std::string said = "an unoptimised build (-O0): its times are no guide to an optimised one's";
    std::string dir = parent_of(program);
    for (int up = 0; up < 4 && dir.size() > 1; ++up, dir = parent_of(dir)) {
        std::string cache;
        if (!fs_read(dir + "/CMakeCache.txt", &cache, 16u << 20)) continue;
        const size_t at = cache.find("\nCMAKE_BUILD_TYPE:");
        if (at == std::string::npos) return {};
        const size_t eq = cache.find('=', at), nl = cache.find('\n', at + 1);
        const std::string type = eq == std::string::npos || eq > nl ? std::string() : cache.substr(eq + 1, nl - eq - 1);
        if (type.empty()) return "a CMake build with no build type, " + said;
        return type == "Debug" ? "a Debug build, " + said : std::string();
    }
    std::string bytes;
    if (!fs_read(program, &bytes, 256u << 20)) return {};
    bool gcc = false, o0 = false;
    for (size_t at = bytes.find("GNU C"), n = 0; at != std::string::npos && n < 64; at = bytes.find("GNU C", at + 5), ++n) {
        const size_t end = bytes.find('\0', at);
        const std::string_view producer = std::string_view(bytes).substr(at, end == std::string::npos ? 512 : std::min<size_t>(end - at, 4096));
        if (producer.find(" -g") == std::string_view::npos && producer.find(" -O") == std::string_view::npos) continue;  // (not a producer's options)
        gcc = true;
        if (producer.find(" -O") == std::string_view::npos || producer.find(" -O0") != std::string_view::npos) o0 = true;
        else return {};  // (one file optimised: the program is taken to be)
    }
    return gcc && o0 ? said : std::string();
}

}  // namespace

// The folder profiles are kept in: those blit keeps for the folder being
// worked in, or of the program's (none: nowhere to keep them).
std::string ProfileFeature::prof_kept_folder() const {
    const std::string* root = workspace_.open_folder();
    const std::string dir = root ? *root : profui_->program.empty() ? std::string() : parent_of(profui_->program);
    return dir.empty() ? std::string() : project_state(dir, "profiles");
}

// The kept profiles' folder listed again (on a worker), if it is another one now.
void ProfileFeature::prof_list_kept() {
    ProfUi& u = *profui_;
    const std::string folder = prof_kept_folder();
    if (folder == u.kept.folder) return;
    u.kept.folder = folder;
    u.kept.files.clear();
    if (folder.empty()) return;
    ++u.kept.busy;
    tasks_.job([this, folder](std::stop_token) -> std::function<void()> {
        std::vector<std::string> files;
        for (const FsEntry& e : fs_list(folder))
            if (!e.dir && e.name.ends_with(".blitprofile")) files.push_back(e.name);
        std::ranges::sort(files, [](const std::string& a, const std::string& b) { return kept_when(a) > kept_when(b); });
        return [this, folder, files = std::move(files)] {
            ProfUi::Kept& k = profui_->kept;
            --k.busy;
            if (k.folder == folder) k.files = files, k.listed = folder;
            status_.redraw();
        };
    });
}

// Whether the program has HIP's code for the GPU in it, asked (on a
// worker) when it is another program now.
void ProfileFeature::prof_gpu_check() {
    ProfUi::GpuCode& g = profui_->gpu_code;
    const std::string program = prof_program();
    if (g.program == program) return;
    g.program = program;
    g.has = program.empty() ? 0 : -1, g.samples_known = program.empty(), g.no_samples.clear();
    if (program.empty()) return;
    tasks_.job([this, program](std::stop_token) -> std::function<void()> {
        const bool has = program_has_gpu_code(program);
        return [this, program, has] {
            ProfUi::GpuCode& code = profui_->gpu_code;
            if (code.program != program) return;
            code.has = has, code.samples_known = !has;
            status_.redraw();
            if (!has) return;
            tasks_.job([this, program](std::stop_token) -> std::function<void()> {
                return [this, program, no = gpu_no_samples(program)] {  // (what its GPU cannot record: its kind marked so in the list)
                    ProfUi::GpuCode& of = profui_->gpu_code;
                    if (of.program == program) of.no_samples = no, of.samples_known = true;
                    status_.redraw();
                };
            });
        };
    });
}

// A profile just made, kept in a folder beside the project (written on a
// worker): its file ("": there is no folder).
std::string ProfileFeature::prof_keep(const std::shared_ptr<Profile>& p, const std::string& folder) {
    if (folder.empty()) return {};
    const std::string name = kept_name(*p);
    ++profui_->kept.busy;
    tasks_.job([this, p, folder, name](std::stop_token) -> std::function<void()> {
        std::string err;
        const bool ok = fs_mkdirs(folder, &err) && fs_write(folder + "/" + name, p->to_json(), &err);
        return [this, folder, name, ok, err] {
            ProfUi::Kept& k = profui_->kept;
            --k.busy;
            if (ok && k.listed == folder && std::ranges::find(k.files, name) == k.files.end()) k.files.insert(k.files.begin(), name);
            if (!ok) profui_->error = "cannot keep the profile: " + err;
            status_.redraw();
        };
    });
    return folder + "/" + name;
}

// "Open a profile…": a file (here, or another machine's) read as whichever
// kind of profile it is (profread.hpp), in a tab of its own.
void ProfileFeature::prof_open_pick() {
    // (The kept profiles' folder where there is one; else the project's.)
    std::string start = prof_kept_folder();
    if (!start.empty() && fs_kind(start) != 2) start = parent_of(parent_of(start));
    status_.ask_file("Open a profile", start.empty() ? std::string() : start + "/", [this](const std::string& path) {
        if (!path.empty()) prof_open_kept(path);
    });
}

// A kept profile read (on a worker), and opened when it has been.
void ProfileFeature::prof_open_kept(const std::string& path) {
    if (path.ends_with(".coz") || path.ends_with("/profile.jsonl")) return perf_.coz_open(path);  // (a causal profile: Coz's)
    ProfUi& u = *profui_;
    for (size_t i = 0; i < u.done_files.size() && i < u.done.size(); ++i)
        if (u.done_files[i] == path) return prof_open(u.done[i]);  // (read already, or made here)
    if (!u.opening.empty()) return;
    u.opening = path;
    ++u.kept.busy;
    tasks_.job([this, path](std::stop_token stop) -> std::function<void()> {
        std::string bytes, why;
        auto p = std::make_shared<Profile>();
        const bool ok = read_profile_file(path, stop, p.get(), &why);  // (blit's own, or another tool's: profread.hpp)
        if (ok) p->finish();
        return [this, path, ok, p, why] {
            ProfUi& ui = *profui_;
            --ui.kept.busy;
            if (ui.opening == path) ui.opening.clear();
            status_.redraw();
            if (!ok) {
                ui.error = "cannot read " + path.substr(path.find_last_of('/') + 1) + ": " + why;
                return;
            }
            if (ui.error.starts_with("cannot read ")) ui.error.clear();  // (an earlier file's failure: this one read)
            ui.add(p, path);
            prof_open(p);
        };
    });
}

namespace {

// What blit's runner said of a Python program, as a page ("" : it cannot be read).
std::string python_page(const std::string& said, const std::string& program) {
    std::string host, there;
    const std::string prefix = split_remote(program, &host, &there) ? remote_prefix(host) : std::string(), name = short_path(program);
    const std::string md = pyrun_waits_markdown(said, name, prefix);
    return md.empty() ? pyrun_objects_markdown(said, name, prefix) : md;
}

// The functions that took the most by themselves, then what the program
// printed: what Recent runs says of a profile whose file has gone.
std::string profile_digest(const Profile& p) {
    std::vector<const ProfileFunc*> by;
    for (const ProfileFunc& f : p.funcs)
        if (f.self) by.push_back(&f);
    std::ranges::stable_sort(by, [](const ProfileFunc* a, const ProfileFunc* b) { return a->self > b->self; });
    std::string out;
    for (size_t i = 0; i < by.size() && i < 20; ++i) out += percent(by[i]->self, p.weight) + "  " + by[i]->name + "\n";
    if (!p.note.empty()) out += "\n" + p.note + "\n";
    return out + (p.output.empty() ? std::string() : "\n" + p.output);
}

}  // namespace

// The recording has news: it has finished (its tab opens), or failed.
void ProfileFeature::prof_sync() {
    ProfUi& u = *profui_;
    perf_.profile_changed();
    status_.redraw();
    if (!u.job) return;
    const ProfileJob::State st = u.job->state();
    if (st != ProfileJob::kDone && st != ProfileJob::kFailed) return;
    if (u.timer) {
        SDL_RemoveTimer(u.timer);
        u.timer = 0;
    }
    if (st == ProfileJob::kFailed) {
        u.error = u.job->error();
        // (xctrace's words when another recording holds the CPU's counters:
        // the cause, and what to do, first.)
        if (u.error.find("lockKPerf") != std::string::npos || u.error.find("could not lock kperf") != std::string::npos)
            u.error = "Another Instruments or xctrace recording holds the CPU profiler (kperf): record again once it ends";
        u.job.reset();
        job_kept(-1, "not recorded: " + u.error, u.error + "\n", {});
        session_.tell(2, "Profiling failed: " + u.error);
        return;
    }
    std::shared_ptr<Profile> p = u.job->result();
    std::shared_ptr<Profile> held = u.job->held();
    const std::string db = u.job->database();
    const std::string trace = u.job->trace(), report = u.job->report(), ran = u.job->request().program;
    const std::string folder = u.job_folder;  // (another project may be open by now)
    const u64 job_started = u.job_started_ns;
    u.job.reset();
    // (Recent runs: what it made, where that is on this machine; another's stays there, and is named.)
    const auto made = [&](const char* name, const std::string& path, const char* summary) {
        std::vector<RunResult> files;
        if (!is_remote(path)) files.push_back({name, path});
        job_kept(0, summary, path + "\n", std::move(files));
    };
    if (!trace.empty()) {
        made("calls.json", trace, "every call, on a timeline");
        return trace_open(trace);  // (VizTracer's)
    }
    if (!p) {
        if (!db.empty() && report.empty()) made("counters.db", db, "the GPU's counters");
        else job_kept(report.empty() ? -1 : 0, report.empty() ? "nothing was recorded" : pyrun_summary(report), report.empty() ? std::string() : python_page(report, ran), report.empty() ? std::vector<RunResult>() : std::vector<RunResult>{{"objects.md", {}, python_page(report, ran)}});
        if (!report.empty()) {
            prof_python_report(report, ran, {}, folder);
            return session_.job_notify("Objects kept", short_path(ran), docs_.front_doc()->id, job_started);
        }
        if (!db.empty()) views_.open_table_file(db);  // (the GPU's counters: the analysis, as the Compute tab)
        return;
    }
    if (held) {  // (allocations: what was still held at the end too, in a tab behind)
        u.add(held, prof_keep(held, folder));
        prof_open(held);
    }
    {
        std::vector<RunResult> files = {{"profile.blitprofile", {}, {}, [p] { return p->to_json(); }}};
        if (held) files.push_back({"held.blitprofile", {}, {}, [held] { return held->to_json(); }});
        if (!report.empty()) files.push_back({"waits.md", {}, python_page(report, ran)});
        job_kept(0, std::to_string(p->samples) + (p->samples == 1 ? " sample" : " samples") + (p->seconds > 0 ? " in " + time_text(p->seconds * 1e9) : std::string()), profile_digest(*p), std::move(files));
    }
    const std::string file = prof_keep(p, folder);
    u.add(p, file);
    prof_open(p);
    if (!report.empty()) prof_python_report(report, ran, file.empty() ? kept_name(*p) : short_path(file), folder);
    session_.job_notify("Profile recorded", short_path(p->program), docs_.front_doc()->id, u.job_started_ns);
}

// What blit's runner said of a Python program's waits or its objects, as a
// page kept beside its profiles (by the name of the profile it is of, if any).
void ProfileFeature::prof_python_report(const std::string& said, const std::string& program, const std::string& profile, const std::string& folder) {
    const std::string name = short_path(program);
    const std::string md = python_page(said, program);
    if (md.empty()) return session_.tell(2, "Profiling failed: what was recorded of " + name + " could not be read");
    std::string file = profile;
    if (file.empty()) {
        Profile p;
        p.program = program;
        p.kind = "objects";
        file = kept_name(p);
    }
    file = file.substr(0, file.rfind('.')) + ".md";
    std::string err;
    if (folder.empty() || !fs_mkdirs(folder, &err) || !fs_write(folder + "/" + file, md, &err) || !panels_.open_report(folder + "/" + file, &md)) panels_.open_page(name, md);  // (nowhere to keep it: shown all the same)
    status_.notify(name + ": " + pyrun_summary(said));
}

// The graph and the list as they were in the stretch of time chosen (all
// of it, with none chosen); the function chosen stays chosen.
void ProfileFeature::prof_narrow(ProfView& v) {
    v.narrow_due = false;
    v.orig = v.t0 < 0 ? v.full : std::make_shared<Profile>(narrow_profile(*v.full, v.t0, v.t1));
    v.flipped = v.focused = nullptr;
    prof_regrow(v);
    v.rel_of = ~0u;  // (counted again)
}

// The tree shown made again from the profile's: of the function focused, if
// one is, and turned over, if it is. The thread and the function chosen stay.
void ProfileFeature::prof_regrow(ProfView& v) {
    const u32 func = v.chosen();
    if (v.focus != ~0u && !v.focused) v.focused = std::make_shared<Profile>(focus_profile(*v.orig, v.focus));
    const std::shared_ptr<Profile>& tree = v.focus != ~0u ? v.focused : v.orig;
    if (v.bottom_up && !v.flipped) v.flipped = std::make_shared<Profile>(invert_profile(*tree));
    v.p = v.bottom_up ? v.flipped : tree;
    prof_view_init(v);
    prof_thread(v, v.thread);
    (void)v.choose(func);  // (not one the filter leaves out)
}

// The profile tab in front narrowed to a stretch of time (t0 < 0: all of it). For the tests.
void ProfileFeature::prof_set_stretch(double t0, double t1) {
    if (!docs_.front_doc()->prof) return;
    ProfView& v = *docs_.front_doc()->prof;
    v.t0 = t0 < 0 ? -1 : t0, v.t1 = t0 < 0 ? -1 : t1;
    prof_narrow(v);
}

// A drag across the timeline let go of: that stretch, or (no more than a
// click) all of it again.
void ProfileFeature::prof_mouse_up() {
    if (!profui_) return;
    for (Doc* d : layout_.front_docs()) {
        if (!d->prof || !d->prof->tl_drag) continue;
        ProfView& v = *d->prof;
        v.tl_drag = false;
        if (v.tl_cols == 0 || v.t1 - v.t0 < v.tl_span / static_cast<double>(v.tl_cols)) v.t0 = v.t1 = -1;
        prof_narrow(v);
    }
}

// Two profiles compared in a tab of their own: the later's flame graph,
// each frame coloured by how its share moved since the earlier, and each
// function's share before and after.
void ProfileFeature::prof_compare(std::shared_ptr<Profile> before, std::shared_ptr<Profile> after) {
    Doc* d = docs_.new_doc();
    d->title = "Compared: " + short_path(after->program) + " " + before->when + " \xE2\x86\x92 " + after->when;
    d->read_only = true;
    auto v = std::make_shared<ProfView>();
    v->p = v->orig = v->full = after;
    v->base = std::move(before);
    v->diff = v->diff_all = std::make_shared<ProfileDiff>(diff_profiles(*v->base, *after));
    prof_view_init(*v);
    if (!v->diff->rows.empty())  // (the function chosen is the list's first, the one that moved most)
        for (u32 j = 0; j < v->order.size(); ++j)
            if (v->order[j] == v->diff->rows[0].func) v->sel = j;
    d->prof = v;
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    perf_.profile_changed();
    status_.redraw();
}

// With a profile's tab in front: another of those made or opened, chosen,
// as what it is compared with (the earlier).
void ProfileFeature::prof_compare_pick() {
    if (!profui_ || !docs_.front_doc()->prof || docs_.front_doc()->prof->diff) return status_.notify("A profile's tab is what is compared");
    ProfUi& u = *profui_;
    const std::shared_ptr<Profile> after = docs_.front_doc()->prof->orig;
    std::vector<std::shared_ptr<Profile>> others;
    std::vector<std::string> items;
    for (const std::shared_ptr<Profile>& p : u.done)
        if (p != after) {
            others.push_back(p);
            items.push_back(kind_title(*p) + ": " + short_path(p->program) + " " + p->when + (p->args.empty() ? std::string() : "  " + p->args));
        }
    if (others.empty()) return status_.notify("No other profile to compare with (make one, or open one kept)");
    status_.choose("Compare with", std::move(items), [this, others, after](int i) {
        if (i >= 0 && static_cast<size_t>(i) < others.size()) prof_compare(others[static_cast<size_t>(i)], after);
    });
}

// "Export the profile…": the profile in front (of a comparison, the later
// one) written for other viewers, as the name given says: speedscope's JSON
// for .json, else collapsed stacks (profwrite.hpp). All of it, whatever thread
// or stretch of time its tab shows.
void ProfileFeature::prof_export() {
    const Doc* d = docs_.front_doc();
    if (!d || !d->prof) return status_.notify("A profile's tab is what is exported", 1);
    const std::shared_ptr<Profile> p = d->prof->orig;
    const std::string* root = workspace_.open_folder();
    const std::string name(path_base(p->program));
    const std::string start = (root ? *root : home_dir()) + "/" + (name.empty() ? std::string("profile") : name) + ".speedscope.json";
    status_.ask("Export to (.json or .folded)", start, [this, p](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        const std::string path = full_path(typed);
        const auto w = std::make_shared<FileWrite>(path, "the profile exported");
        if (std::string no; !writes_.write_ask(*w, &no)) return no;
        tasks_.job([this, p, w, path, refuse = status_.ask_again()](std::stop_token) -> std::function<void()> {
            std::string why;
            const bool ok = w->put(profile_exported(*p, path), &why);
            return [this, w, path, ok, why, refuse] {
                if (ok) writes_.write_kept(std::move(*w)), status_.notify("Exported the profile to " + std::string(path_base(path)) + (path.ends_with(".json") ? " (speedscope's JSON)" : " (collapsed stacks)"));
                else refuse("Cannot export the profile: " + why);
            };
        });
        return {};
    });
}

// A profile made elsewhere (read from a file, for the tests): among those
// made, and in a tab.
void ProfileFeature::prof_take_profile(std::shared_ptr<Profile> p) {
    p->finish();
    profui_->add(p, {});
    prof_open(std::move(p));
}

// A profile in a tab of its own (the one it has already, if it has one).
// Its times show in the code from now on.
void ProfileFeature::prof_open(std::shared_ptr<Profile> p) {
    ProfUi& u = *profui_;
    u.shown = p;
    u.notes.clear();
    u.where.clear();
    panels_.panel_focus(false);  // (the profile's tab, in front, has the keyboard: the panel's Profile tab had it to start the recording)
    u64 have = 0;
    layout_.each_tab([&](Doc& d, bool) {
        if (!have && d.prof && d.prof->orig == p) have = d.id;
    });
    if (have) {
        input_.keys_back(layout_.tab_split(have));
        return docs_.show_doc(have);
    }
    input_.keys_to_open_target();  // (not in the terminals' split, its few rows)
    Doc* d = docs_.new_doc();
    d->title = kind_title(*p) + ": " + short_path(p->program) + " " + p->when;
    d->read_only = true;
    auto v = std::make_shared<ProfView>();
    v->p = v->orig = v->full = p;
    prof_view_init(*v);
    d->prof = v;
    docs_.show_doc(d->id);
    perf_.profile_changed();
    status_.redraw();
}

// ---------------------------------------------------------------- the panel's tab

void ProfileFeature::prof_panel_draw(TextBox& box, bool focused) {
    ProfUi& u = *profui_;
    Font& font = frame_.font();
    const u32 cols = box.cols, rows = box.rows;
    u.rows.assign(rows, {});
    // Where it runs, and with what.
    std::string host, there;
    // (No program chosen yet: the project's machine, not this one's. A remote
    // project's tab said "xctrace, local" until a program was chosen.)
    const std::string root_now = workspace_.build_root();
    const bool remote = split_remote(u.program, &host, &there) || (u.program.empty() && split_remote(root_now, &host, &there));
    std::string tool;
    if (remote) {
        for (const std::shared_ptr<Remote>& r : Remote::all())
            if (r->host() == host && r->state() == Remote::kReady) tool = profiler_for(r->system());
    } else {
#if defined(__APPLE__)
        tool = "xctrace";
#else
        tool = "perf";
#endif
    }
    prof_gpu_check();
    prof_kind_default();
    // (A Python program's: what records it, as the recording will choose.)
    const std::string shown_program = prof_program(true);
    const bool python = python_program(shown_program);
    const bool matlab = !u.matlab.empty();  // (a MATLAB run configuration's: MATLAB's profiler, of its time)
    if ((python ? python_kind_at(u.kind) >= std::size(kPythonKinds) : ProfileRequest::python_only(u.kind)) || matlab) u.kind = ProfileRequest::kTime;
    std::string py_by;
    if (python) {
        const char* chosen = SDL_getenv("BLIT_PY_PROFILER");
        const std::string want = chosen ? chosen : "";
#if defined(__APPLE__)
        const bool sampler_may = remote || ::geteuid() == 0;  // (on a Mac, py-spy and Tachyon need root)
#else
        const bool sampler_may = true;
#endif
        py_by = u.kind == ProfileRequest::kMemory ? "memray"
                : u.kind == ProfileRequest::kPyLines ? "line_profiler"
                : u.kind == ProfileRequest::kPyTrace ? "VizTracer"
                : u.kind != ProfileRequest::kTime ? "blit's sampler"
                : want == "cprofile"              ? "cProfile"
                : want == "py-spy"                ? "py-spy"
                : want == "tachyon"               ? "Tachyon, else cProfile"
                : sampler_may                     ? "Tachyon or py-spy, else cProfile"
                                                  : "cProfile";
    }
    const std::string by = matlab                                 ? std::string("MATLAB's profiler")
                           : python                               ? py_by
                           : u.kind == ProfileRequest::kAllocations ? std::string("blit's sampler")
                           : u.kind == ProfileRequest::kGpuCounters ? std::string("rocprof-compute")
                           : ProfileRequest::gpu(u.kind)           ? std::string("rocprofv3")
                           : tool.empty()                           ? std::string("Profiler")
                           : tool == "perf"                         ? "perf"
                                                                    : "xctrace";
    // (A GPU's kinds are offered once the program is known to have HIP's
    // code: said, while none is chosen, so that rocprofv3 is not missed.)
    const bool unchosen = u.program.empty() && shown_program.empty();
    put(box, font, 1, 0, fit_text(by + (remote ? " on " + hop_label(host) : ", local") + (unchosen && !python && !matlab ? " \xC2\xB7 choose the program (a HIP program's kernels: rocprofv3)" : ""), cols), ink::kMuted);
    u32 r = 2;
    // A field: its heading, and under it its value, or (quietly) what it is when not set.
    auto field = [&](const char* label, const std::string& value, const char* none, ProfUi::Act act, const std::string& made = {}, const std::string& note = {}) {
        if (r + 1 >= rows) return;
        put(box, font, r, 0, label, ink::kHeading);
        u.rows[r] = {act, 0};
        u.rows[r + 1] = {act, 0};
        std::string shown = value;
        shown = tilde_path(shown);
        const u32 room = cols > 2 ? cols - 2 : 1;
        if (value.empty() && !made.empty()) {  // (none chosen: the build's, which Record takes)
            std::string m = made;
            if (const std::string root = workspace_.build_root(); !root.empty() && m.starts_with(root + "/")) m = m.substr(root.size() + 1);
            const u32 c = put(box, font, r + 1, 2, fit_text(m, room > width_of(note) + 1 ? room - width_of(note) - 1 : 1, true), ink::kText);
            if (c + 1 + width_of(note) <= cols) put(box, font, r + 1, c + 1, note, ink::kMuted);
        } else if (value.empty()) {
            put(box, font, r + 1, 2, fit_text(none, room), ink::kMuted);
        } else {
            put(box, font, r + 1, 2, fit_text(shown, room, true), ink::kText);  // (a long path loses its start)
        }
        r += 2;
    };
    std::string made, debugged, debug_args, debug_cwd;
    if (u.program.empty() && u.matlab.empty()) {
        build_.debug_target(&debugged, &debug_args, &debug_cwd);
        made = !debugged.empty() && !debugged.starts_with("-m ") ? debugged : build_.build_program();
    }
    field("Program", u.program, "Choose a program\xE2\x80\xA6", ProfUi::kProgram, made, made == debugged ? "\xC2\xB7 the Debug tab's" : "\xC2\xB7 the build's");
    field("Arguments", u.program.empty() && !made.empty() && made == debugged && !u.args_given ? debug_args : u.args, "None", ProfUi::kArgs);  // (the Debug tab's, with its program)
    if (!matlab) field("Input file", u.input, "None", ProfUi::kInput);  // (matlab -batch reads none)
    field("Working directory", u.cwd, "The program's folder", ProfUi::kCwd);
    if (r < rows) {  // what is recorded: chosen in turn
        u.rows[r] = {ProfUi::kKind, 0};
        const u32 c = put(box, font, r, 0, "Measure", ink::kText);  // (not "Record": the button under it is)
        put(box, font, r++, c + 2,
            fit_text(python ? python_kind_name(u.kind) : kind_name(u.kind), cols > c + 2 ? cols - c - 2 : 1), ink::kMuted);
    }
    ++r;
    if (r < rows) {  // record, or stop: the button, with its key on the right
        const bool running = u.job != nullptr || (u.measuring && u.measuring->stop_possible() && !u.measuring->stop_requested());
        u.rows[r] = {running ? ProfUi::kStop : ProfUi::kRecord, 0};
        const u32 room = cols > 3 ? cols - 3 : 1;
        u32 c = put(box, font, r, 0, running ? "\xE2\x96\xA0 Stop" : "\xE2\x97\x8F Record", running ? ink::kText : ink::kAccentStrong);
        std::string after;
        if (running && u.job) {  // (what is only counted, perf stat's, has no job: the row stops that)
            char t[64];
            std::snprintf(t, sizeof t, "%.1f s", u.job->elapsed());
            after = u.job->state() == ProfileJob::kRecording ? std::string(t) : u.job->status() + "\xE2\x80\xA6";
        } else if (!running && u.program.empty() && made.empty()) {
            after = "choose a program first";
        }
        if (!running && !after.empty() && c + 2 + width_of(after) > room) after = "no program";  // (whole, or shorter: never cut)
        if (!after.empty() && c + 2 + width_of(after) <= room) put(box, font, r, c + 2, after, ink::kMuted);
        if (cols > 3) put(box, font, r, cols - 1, "r", ink::kMuted);
        ++r;
    }
    if (!u.error.empty())  // (all of it, wrapped: its end is often what to do)
        for (std::string& line : wrap_words(u.error, cols))
            if (r < rows) put(box, font, r++, 0, line, ink::kError);
    ++r;
    if (r < rows && !python && !matlab) {  // (a Python program's stacks are its Python's, a MATLAB one's MATLAB's)
        u.rows[r] = {ProfUi::kDwarf, 0};
        // (How perf walks the stack: frame pointers, or DWARF for code built without them.)
        const u32 c = put(box, font, r, 0, "Call stack", ink::kText);
        put(box, font, r++, c + 2, u.dwarf ? "DWARF" : "Frame pointers", ink::kMuted);
    }
    if (r < rows) {
        u.rows[r] = {ProfUi::kAnnotate, 0};
        put(box, font, r++, 0, fit_text(std::string(u.annotate ? "\xE2\x97\x89" : "\xE2\x97\x8B") + " Inline performance labels", cols), u.annotate ? ink::kText : ink::kMuted);
    }
    ++r;
    // The profiles: those made (or read) since blit started, then those kept
    // beside the project that have not been read yet.
    prof_list_kept();
    std::vector<std::string> kept;
    const std::string folder = u.kept.listed;
    for (const std::string& f : u.kept.files)
        if (std::ranges::find(u.done_files, folder + "/" + f) == u.done_files.end()) kept.push_back(f);
    if (r < rows && (!u.done.empty() || !kept.empty())) {
        const u32 c = put(box, font, r, 0, "Profiles", ink::kHeading);
        put(box, font, r++, c + 1, std::to_string(u.done.size() + kept.size()), ink::kMuted);
    }
    for (u32 i = 0; i < u.done.size() && r < rows; ++i, ++r) {
        const Profile& p = *u.done[i];
        u.rows[r] = {ProfUi::kOpen, i};
        const bool on = u.shown == u.done[i];
        if (on) put(box, font, r, 0, "\xE2\x96\xB8", ink::kAccent);  // (the one shown)
        const u32 c = put(box, font, r, 2, fit_text(short_path(p.program), cols > 2 ? cols - 2 : 1), on ? ink::kStrong : ink::kText);
        char t[96];
        if (p.kind == "memory") std::snprintf(t, sizeof t, "%s  memory %s", p.when.c_str(), size_text(p.weight).c_str());
        else if (p.kind == "allocations") std::snprintf(t, sizeof t, "%s  allocated %s", p.when.c_str(), size_text(p.weight).c_str());
        else if (p.kind == "held") std::snprintf(t, sizeof t, "%s  held %s", p.when.c_str(), size_text(p.weight).c_str());
        else if (p.kind == "heap") std::snprintf(t, sizeof t, "%s  heap %s", p.when.c_str(), size_text(p.weight).c_str());
        else if (p.kind == "build") std::snprintf(t, sizeof t, "%s  build %s", p.when.c_str(), time_text(static_cast<double>(p.weight)).c_str());
        else if (p.kind == "imports") std::snprintf(t, sizeof t, "%s  imports %s", p.when.c_str(), time_text(static_cast<double>(p.weight)).c_str());
        else if (p.kind == "waiting") std::snprintf(t, sizeof t, "%s  waiting %s", p.when.c_str(), time_text(static_cast<double>(p.weight)).c_str());
        else if (p.kind == "gpu") std::snprintf(t, sizeof t, "%s  GPU %s", p.when.c_str(), time_text(static_cast<double>(p.weight)).c_str());
        else if (p.kind == "gpusamples") std::snprintf(t, sizeof t, "%s  %s samples", p.when.c_str(), with_commas(p.samples).c_str());
        else std::snprintf(t, sizeof t, "%s  %s", p.when.c_str(), time_text(p.seconds * 1e9).c_str());
        if (c + 4 < cols) put(box, font, r, c + 2, fit_text(t, cols - c - 2), ink::kMuted);
    }
    for (u32 i = 0; i < kept.size() && r < rows; ++i, ++r) {
        u.rows[r] = {ProfUi::kOpenKept, i};
        const std::string path = folder + "/" + kept[i];
        const u32 c = put(box, font, r, 2, fit_text(kept_shown(kept[i]), cols > 2 ? cols - 2 : 1), ink::kMuted);
        if (u.opening == path && c + 4 < cols) put(box, font, r, c + 2, "Opening\xE2\x80\xA6", ink::kMuted);
    }
    // The threads of the profile shown, when it has more than one: the graph of all, or of one.
    const ProfView* view = nullptr;
    layout_.each_tab([&](Doc& d, bool) {
        if (d.prof && d.prof->orig == u.shown) view = d.prof.get();
    });
    if (view && view->p->by_thread.size() > 1) {
        const Profile& p = *view->p;
        ++r;
        if (r < rows) {
            const u32 c = put(box, font, r, 0, "Threads", ink::kHeading);
            put(box, font, r++, c + 1, std::to_string(p.by_thread.size()), ink::kMuted);
        }
        for (u32 i = 0; i <= p.by_thread.size() && r < rows; ++i, ++r) {
            u.rows[r] = {ProfUi::kThread, i};
            const bool on = view->thread == static_cast<int>(i) - 1;
            if (on) put(box, font, r, 0, "\xE2\x96\xB8", ink::kAccent);
            const std::string name = i == 0 ? std::string("All threads") : p.by_thread[i - 1].name;
            const u32 c = put(box, font, r, 2, fit_text(name, cols > 2 ? cols - 2 : 1), on ? ink::kStrong : ink::kText);
            if (i > 0 && c + 6 < cols) put(box, font, r, c + 2, percent(p.by_thread[i - 1].weight, p.weight), ink::kMuted);
        }
    }
    // The row chosen (with the keyboard): the nearest one that does something.
    if (u.sel >= rows || u.rows[u.sel].act == ProfUi::kNone) {
        u.sel = 0;
        for (u32 k = 0; k < rows; ++k)
            if (u.rows[k].act != ProfUi::kNone) {
                u.sel = k;
                break;
            }
    }
    if (u.sel < rows && u.rows[u.sel].act != ProfUi::kNone) {
        const ProfUi::Act a = u.rows[u.sel].act;
        const bool a_field = a == ProfUi::kProgram || a == ProfUi::kArgs || a == ProfUi::kInput || a == ProfUi::kCwd;
        for (u32 k = 0; k < rows; ++k)  // (a field's value, not its heading: one row lit)
            if (a_field ? k > 0 && u.rows[k].act == a && u.rows[k - 1].act == a : k == u.sel) light_row(box, k, focused);
    }
}

// What a row of the panel does.
void ProfileFeature::prof_do(u32 row) {
    ProfUi& u = *profui_;
    if (row >= u.rows.size()) return;
    const ProfUi::Row it = u.rows[row];
    u.sel = row;
    perf_.profile_changed();
    status_.redraw();
    switch (it.act) {
        case ProfUi::kProgram: {
            // The box that opens files, choosing a program (on another machine too: ssh://).
            const std::string* root = workspace_.open_folder();
            // (From the program shown: the one chosen, else the build's.)
            const std::string shown = prof_program();
            std::string start = shown.empty() ? (root ? *root : workspace_.default_workdir()) + "/" : shown;
            start = tilde_path(start);
            status_.ask_file("Program", start, [this](const std::string& path) {
                ProfUi& v = *profui_;
                v.program = path, v.program_given = true;
                v.matlab.clear();
                v.cwd.clear(), v.cwd_given = false;
                v.error.clear();
                perf_.profile_changed();
                status_.redraw();
            });
            break;
        }
        case ProfUi::kArgs:
            status_.ask("Arguments", u.args, [this](const std::string& typed) {
                profui_->args = typed, profui_->args_given = true;
                perf_.profile_changed();
                status_.redraw();
            });
            break;
        case ProfUi::kInput: {
            const std::string shown = prof_program();
            const std::string start = !u.input.empty() ? u.input : (!u.cwd.empty() ? u.cwd : !workspace_.build_root().empty() ? workspace_.build_root() : shown.empty() ? workspace_.default_workdir() : parent_of(shown)) + "/";
            status_.ask_file("Input file: what the program reads as its standard input", tilde_path(start), [this](const std::string& path) {
                profui_->input = path;
                perf_.profile_changed();
                status_.redraw();
            });
            if (!u.input.empty()) status_.find_ask_footer("Backspace on its row in the Profile tab: none again");
            break;
        }
        case ProfUi::kCwd: {
            std::string start = u.cwd.empty() ? (u.program.empty() ? workspace_.default_workdir() : parent_of(u.program)) + "/" : u.cwd + "/";
            start = tilde_path(start);
            status_.ask_folder("Working directory", start, [this](const std::string& dir) {
                profui_->cwd = dir, profui_->cwd_given = true;
                perf_.profile_changed();
                status_.redraw();
            });
            break;
        }
        case ProfUi::kRecord: prof_record(); break;
        case ProfUi::kStop: prof_stop(); break;
        case ProfUi::kDwarf: u.dwarf = !u.dwarf; break;
        case ProfUi::kKind: {  // (the GPU's three after the four, for a program with the GPU's code in it)
            if (!u.matlab.empty()) break;  // (a MATLAB run configuration's: its time alone)
            u.kind_chosen = true;
            if (const std::string p = prof_program(); python_program(p)) {  // (a Python program's: what its own tools can say)
                status_.choose("Record", python_kind_items(u.kind), [this](int k) {
                    if (k < 0 || static_cast<size_t>(k) >= std::size(kPythonKinds)) return;
                    if (profui_->kind != kPythonKinds[k]) profui_->error.clear();
                    profui_->kind = kPythonKinds[k];
                    status_.redraw();
                });
                input_.find_set_rows(python_kind_items(u.kind), std::min(python_kind_at(u.kind), std::size(kPythonKinds) - 1));
                break;
            }
            // (A list of what can be recorded, the one chosen marked: not a
            // cycle read one Enter at a time.)
            const int n = u.gpu_code.has == 1 ? 7 : 4;
            const std::string no_samples = u.gpu_code.no_samples;
            status_.choose("Record", kind_items(n, u.kind, no_samples), [this, n, no_samples](int k) {
                if (k < 0 || k >= n) return;
                if (k == ProfileRequest::kGpuSamples && !no_samples.empty()) return status_.notify("This GPU cannot sample its PCs: " + no_samples, 1);
                if (profui_->kind != static_cast<ProfileRequest::Kind>(k)) profui_->error.clear();  // (the last kind's failure is not this one's)
                profui_->kind = static_cast<ProfileRequest::Kind>(k);
                status_.redraw();
            });
            input_.find_set_rows(kind_items(n, u.kind, no_samples), static_cast<size_t>(u.kind));  // (the choice on the one chosen)
            break;
        }
        case ProfUi::kAnnotate:
            u.annotate = !u.annotate;
            perf_.views_stale();
            break;
        case ProfUi::kOpen:
            if (it.index < u.done.size()) prof_open(u.done[it.index]);
            break;
        case ProfUi::kOpenKept: {  // (the nth of those not read yet, as drawn)
            std::string path;
            u32 n = 0;
            for (const std::string& f : u.kept.files) {
                const std::string full = u.kept.listed + "/" + f;
                if (std::ranges::find(u.done_files, full) != u.done_files.end()) continue;
                if (n++ == it.index) path = full;
            }
            if (!path.empty()) prof_open_kept(path);
            break;
        }
        case ProfUi::kThread:  // the graph of all the threads, or of one, in the tab of the profile shown
            layout_.each_tab([&](Doc& d, bool) {
                if (d.prof && d.prof->orig == u.shown) prof_thread(*d.prof, static_cast<int>(it.index) - 1);
            });
            break;
        case ProfUi::kNone: break;
    }
}

void ProfileFeature::prof_panel_click(int row, int col, const SDL_MouseButtonEvent& b) {
    (void)col;
    if (b.button != SDL_BUTTON_LEFT || row < 0) return;
    prof_do(static_cast<u32>(row));
}

bool ProfileFeature::prof_panel_key(const SDL_KeyboardEvent& k) {
    ProfUi& u = *profui_;
    const u32 n = static_cast<u32>(u.rows.size());
    auto step = [&](int by) {  // to the next row that does something (a field is one stop)
        u32 at = u.sel;
        const ProfUi::Row from = at < n ? u.rows[at] : ProfUi::Row{};
        for (u32 tries = 0; tries < n; ++tries) {
            at = static_cast<u32>((static_cast<int>(at) + by + static_cast<int>(n)) % static_cast<int>(n));
            if (u.rows[at].act != ProfUi::kNone && (u.rows[at].act != from.act || u.rows[at].index != from.index)) break;
        }
        u.sel = at;
    };
    switch (k.key) {
        case SDLK_UP: step(-1); break;
        case SDLK_DOWN: step(1); break;
        case SDLK_HOME:  // the first row that does something, or the last
        case SDLK_END:
            if (!n) return false;
            u.sel = k.key == SDLK_HOME ? n - 1 : 0;
            step(k.key == SDLK_HOME ? 1 : -1);
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_SPACE: prof_do(u.sel); return true;
        case SDLK_BACKSPACE:  // the Input file row: none again
        case SDLK_DELETE:
            if (u.sel >= n || u.rows[u.sel].act != ProfUi::kInput) return false;
            u.input.clear();
            break;
        case SDLK_D:  // the Call stack row: frame pointers or DWARF (a profile whose stacks are cut short says to)
            if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
            u.dwarf = !u.dwarf;
            status_.notify(std::string("Call stacks by ") + (u.dwarf ? "DWARF (r records again)" : "frame pointers"));
            break;
        case SDLK_R:
            if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
            if (u.job || (u.measuring && !u.measuring->stop_requested())) prof_stop();
            else prof_record();
            break;
        default: return false;
    }
    perf_.profile_changed();
    status_.redraw();
    return true;
}

// ---------------------------------------------------------------- a profile's tab

// The graph of one thread (or, -1, of all of them): zoomed out to its root,
// its functions by their own time in it.
// The tree shown taken in: each node's depth, the roots (of all threads and
// of each), the deepest; the functions in order.
void ProfileFeature::prof_view_init(ProfView& v) {
    const Profile& p = *v.p;
    v.depth.assign(p.nodes.size(), 0);
    v.is_root.assign(p.nodes.size(), false);
    v.is_root[0] = true;
    v.deepest = 0;
    for (const ProfileThread& t : p.by_thread) v.is_root[t.root] = true;
    for (u32 n = 1; n < p.nodes.size(); ++n) {  // (a node comes after its parent)
        if (v.is_root[n]) continue;
        v.depth[n] = static_cast<u16>(v.depth[p.nodes[n].parent] + 1);
        v.deepest = std::max(v.deepest, v.depth[n]);
    }
    v.order = v.orig->by_self();
    v.whole = v.orig->weight;
    v.keep_named();
}

// The graph turned over (bottom-up), or back; the thread and the function
// chosen stay as they were.
void ProfileFeature::prof_flip(ProfView& v) {
    v.bottom_up = !v.bottom_up;
    prof_regrow(v);
}

// The chosen function's callers and callees, with their weights: each place
// it is in the top-down tree (under the thread shown) gives what called it
// there and what it called, as much as they weighed there.
void ProfileFeature::prof_relations(ProfView& v) {
    const Profile& o = *v.orig;
    const u32 focus = v.chosen();
    v.rel_of = focus;
    v.rel_thread = v.thread;
    v.rel.clear();
    v.rel_sel = v.rel_top = 0;
    if (focus == ~0u) return;
    const u32 root = v.thread < 0 ? 0 : o.by_thread[static_cast<size_t>(v.thread)].root;
    std::vector<bool> roots(o.nodes.size(), false), under(o.nodes.size(), false);
    roots[0] = true;
    for (const ProfileThread& t : o.by_thread) roots[t.root] = true;
    under[root] = true;
    std::map<u32, u64> callers, callees;
    for (u32 n = 1; n < o.nodes.size(); ++n) {
        if (roots[n]) continue;
        under[n] = under[o.nodes[n].parent];
        if (!under[n] || o.nodes[n].func != focus) continue;
        if (const u32 up = o.nodes[n].parent; !roots[up]) callers[o.nodes[up].func] += o.nodes[n].total;
        for (const u32 k : o.nodes[n].kids) callees[o.nodes[k].func] += o.nodes[k].total;
    }
    auto add = [&](const std::map<u32, u64>& m, u8 kind) {
        v.rel.push_back({kind, 0, 0});  // (its heading: which it is, in func)
        std::vector<ProfView::Rel> rows;
        for (const auto& [f, w] : m) rows.push_back({f, w, kind});
        std::ranges::sort(rows, [](const ProfView::Rel& a, const ProfView::Rel& b) { return a.weight > b.weight; });
        v.rel.insert(v.rel.end(), rows.begin(), rows.end());
    };
    add(callers, 1);
    add(callees, 2);
    while (v.rel_sel < v.rel.size() && v.rel[v.rel_sel].kind == 0) ++v.rel_sel;
}

void ProfileFeature::prof_thread(ProfView& v, int i) {
    if (v.diff) i = -1;  // (a comparison is of all of it)
    const Profile& p = *v.p;
    const Profile& o = *v.orig;
    v.thread = i >= 0 && i < static_cast<int>(p.by_thread.size()) ? i : -1;
    v.root = v.zoom = v.thread < 0 ? 0 : p.by_thread[static_cast<size_t>(v.thread)].root;
    v.hover = -1;
    v.sel = v.top = v.shift = 0;
    v.shift_auto = true;
    if (v.thread < 0) {
        v.self_w.clear(), v.total_w.clear();
        v.order = o.by_self();
        v.whole = o.weight;
    } else {
        // (The weights are the top-down tree's, whichever is shown.)
        const u32 oroot = o.by_thread[static_cast<size_t>(v.thread)].root;
        o.weights_under(oroot, &v.self_w, &v.total_w);
        v.whole = o.nodes[oroot].total;
        v.order.clear();
        for (u32 f = 1; f < p.funcs.size(); ++f)
            if (v.total_w[f]) v.order.push_back(f);
        std::ranges::sort(v.order, [&](u32 a, u32 b) { return v.self_w[a] != v.self_w[b] ? v.self_w[a] > v.self_w[b] : v.total_w[a] > v.total_w[b]; });
    }
    v.keep_named();
    v.key = 0;
    perf_.profile_changed();
    status_.redraw();
}

namespace {

// The frames' colours: warm for the program's own code, cool for the
// libraries', each a hue mixed into the background so that the text on it
// reads in a light theme and a dark one.
void make_colours(const Theme& t, float out[8][4]) {
    static const float kHue[8][3] = {
        {0, 0, 0}, {0.93f, 0.40f, 0.28f}, {0.96f, 0.58f, 0.22f}, {0.86f, 0.33f, 0.42f}, {0.92f, 0.70f, 0.30f}, {0.44f, 0.58f, 0.78f}, {0.50f, 0.66f, 0.66f}, {0, 0, 0},
    };
    const float* accent = t.palette[kInkAccent];
    for (u32 i = 1; i < 8; ++i) {
        const float* h = i == kFocusTone ? accent : kHue[i];
        for (int c = 0; c < 3; ++c) out[i][c] = t.bg[c] + (h[c] - t.bg[c]) * (i == kFocusTone ? 0.6f : 0.52f);
        out[i][3] = 1;
    }
}

// A comparison's frames: 1 grown much, 2 grown, 3 about the same, 4 shrunk,
// 5 shrunk much (and new: as grown much); 7 the one chosen.
void make_diff_colours(const Theme& t, float out[8][4]) {
    static const float kHue[8][3] = {
        {0, 0, 0}, {0.90f, 0.25f, 0.22f}, {0.88f, 0.55f, 0.45f}, {0.55f, 0.55f, 0.58f}, {0.48f, 0.62f, 0.86f}, {0.22f, 0.45f, 0.92f}, {0.55f, 0.55f, 0.58f}, {0, 0, 0},
    };
    const float* accent = t.palette[kInkAccent];
    for (u32 i = 1; i < 8; ++i) {
        const float* h = i == kFocusTone ? accent : kHue[i];
        for (int c = 0; c < 3; ++c) out[i][c] = t.bg[c] + (h[c] - t.bg[c]) * (i == kFocusTone ? 0.6f : i == 3 ? 0.35f : 0.55f);
        out[i][3] = 1;
    }
}

// The tone of a frame compared: by how its share of the time moved.
// What a comparison came to in all: "0.72 s → 0.09 s (−87%)".
std::string diff_headline(const ProfileDiff& d) {
    const double b = static_cast<double>(d.weight_before), a = static_cast<double>(d.weight_after);
    std::string s = amount_text(b, d.unit) + " \xE2\x86\x92 " + amount_text(a, d.unit);
    if (b > 0) {
        char pct[32];
        const double p = 100.0 * (a - b) / b;
        std::snprintf(pct, sizeof pct, std::abs(p) >= 10 ? "%+.0f%%" : "%+.1f%%", p);
        std::string t = pct;
        if (t[0] == '-') t.replace(0, 1, "\xE2\x88\x92");
        s += " (" + t + ")";
    }
    return s;
}

u32 diff_tone(double before, double after) {
    if (before < 0) return 1;  // (a path the earlier profile had not)
    const double d = after - before;
    if (std::abs(d) < 0.005) return 3;
    if (d > 0) return d >= 0.05 ? 1 : 2;
    return d <= -0.05 ? 5 : 4;
}

}  // namespace

// The flame graph, the timeline's lanes and the list's bars, drawn in
// pixels over the tab's cells (its words stay the cells'): each frame a
// box at its exact width, rounded, a gap between it and its neighbours,
// its name inside where it fits and its share of the time after that.
// What a frame is decides its colour: the program's own code warm, a
// library's a cool grey-blue, each the deeper the more of its time is its
// own (where the time goes reads as heat); the frames above the one zoomed
// into quiet; the function chosen in the accent; compared, a scale from
// red (grown) through grey to blue (shrunk). Each mixed into the
// background, so a light theme and a dark one both read; its name in
// whichever of dark and light text reads on it.
namespace {

struct ProfPaint {
    float bg[4], fg[4], muted[4], accent[4];
    bool dark = true;
};

void paint_profile(UiPaint& ui, const ProfView& v, const ProfPaint& k, int cw, int ch, float scale, float label_pt, u32 after, int clip_x1, int clip_y1) {
    auto mixed = [&](float out[4], const float* hue, float t) {
        for (int i = 0; i < 3; ++i) out[i] = k.bg[i] + (hue[i] - k.bg[i]) * t;
        out[3] = 1;
    };
    auto lum = [](const float* c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; };
    static const float kOwn[3] = {0.96f, 0.50f, 0.20f}, kSand[3] = {0.60f, 0.57f, 0.53f}, kLib[3] = {0.47f, 0.58f, 0.76f};
    static const float kGrew[3] = {0.89f, 0.30f, 0.27f}, kShrank[3] = {0.27f, 0.52f, 0.92f};
    static const float kInkDark[4] = {0.09f, 0.09f, 0.11f, 1}, kInkLight[4] = {0.97f, 0.97f, 0.98f, 1};
    ui.after(after);
    ui.clip(v.x, v.y, clip_x1, clip_y1);
    const int left = v.x + v.pad_x, top = v.y + v.pad_y;
    const int gap = std::max(1, static_cast<int>(std::lround(scale)));
    const float radius = 2.5f * scale;
    const int text_pad = static_cast<int>(std::lround(5 * scale));
    // A frame: its box, and its words.
    auto frame = [&](const ProfView::Box& b, bool hot) {
        const int x0 = left + static_cast<int>(std::lround(b.x0 * cw)), x1 = left + static_cast<int>(std::lround(b.x1 * cw)) - gap;
        const int y0 = top + static_cast<int>(b.row) * ch + gap, h = ch - gap;
        const int w = std::max(1, x1 - x0);
        float fill[4];
        const float heat = std::clamp(b.heat, 0.0f, 1.0f);
        switch (b.kind) {
            case ProfView::kAncestor: mixed(fill, k.muted, k.dark ? 0.24f : 0.18f); break;
            case ProfView::kOwn: {  // (sand where little of its time is its own, to a full orange where all of it is)
                const float t = std::sqrt(heat);
                float hue[3];
                for (int i = 0; i < 3; ++i) hue[i] = kSand[i] + (kOwn[i] - kSand[i]) * t;
                mixed(fill, hue, (k.dark ? 0.40f : 0.34f) + 0.52f * t);
                break;
            }
            case ProfView::kLib: mixed(fill, kLib, (k.dark ? 0.30f : 0.24f) + 0.36f * std::sqrt(heat)); break;
            case ProfView::kFocus: break;  // (its own colour, below: the ring says it is the one chosen)
            case ProfView::kDiff1: mixed(fill, kGrew, 0.80f); break;
            case ProfView::kDiff2: mixed(fill, kGrew, 0.42f); break;
            case ProfView::kDiff3: mixed(fill, k.muted, 0.26f); break;
            case ProfView::kDiff4: mixed(fill, kShrank, 0.42f); break;
            case ProfView::kDiff5: mixed(fill, kShrank, 0.80f); break;
        }
        if (b.kind == ProfView::kFocus) {  // (the function chosen: as its kind would be, ringed)
            const float t = std::sqrt(heat);
            if (b.own) {
                float hue[3];
                for (int i = 0; i < 3; ++i) hue[i] = kSand[i] + (kOwn[i] - kSand[i]) * t;
                mixed(fill, hue, (k.dark ? 0.40f : 0.34f) + 0.52f * t);
            } else {
                mixed(fill, kLib, (k.dark ? 0.30f : 0.24f) + 0.36f * t);
            }
        }
        const int ring = std::max(2, 2 * gap);
        if (hot || b.kind == ProfView::kFocus) ui.rect(x0 - ring, y0 - ring, w + 2 * ring, h + 2 * ring, hot ? k.fg : k.accent, radius + static_cast<float>(ring));
        if (hot && b.kind == ProfView::kFocus) ui.rect(x0 - gap, y0 - gap, w + 2 * gap, h + 2 * gap, k.accent, radius + static_cast<float>(gap));
        ui.rect(x0, y0, w, h, fill, std::min(radius, w / 2.0f));
        if (w < cw * 4 + 2 * text_pad) return;  // (room for a few letters and "…", or none: no "m…")
        const float* ink = lum(fill) > 0.5f ? kInkDark : kInkLight;
        const int lw = ui.text(x0 + text_pad, y0, h, b.label, label_pt, ink, b.kind == ProfView::kFocus, w - 2 * text_pad);
        (void)lw;
    };
    const ProfView::Box* hot = nullptr;
    for (const ProfView::Box& b : v.boxes) {
        if (static_cast<int>(b.node) == v.hover) hot = &b;
        else if (b.kind != ProfView::kFocus) frame(b, false);
    }
    for (const ProfView::Box& b : v.boxes)  // (then the function chosen, its rings over its neighbours)
        if (b.kind == ProfView::kFocus && &b != hot) frame(b, false);
    if (hot) frame(*hot, true);  // (last: its ring over everything)
    // The timeline's lanes: an area as tall as the thread ran in each
    // stretch (of the most it ran in one), a line along its top, over a
    // hairline where it did not run.
    auto lane = [&](u32 row, u32 col0, const std::vector<float>& levels, const float* hue, bool solid) {
        const int y_base = top + static_cast<int>(row + 1) * ch - gap;
        const int x_from = left + static_cast<int>(col0) * cw, x_to = left + static_cast<int>(col0 + levels.size()) * cw;
        ui.rect(x_from, y_base - gap, x_to - x_from, gap, k.muted, 0, 0.35f);
        const int most = ch - 3 * gap, cap = std::max(2, static_cast<int>(std::lround(2 * scale)));
        for (size_t c = 0; c < levels.size(); ++c) {
            if (levels[c] < 0) continue;
            const int hgt = std::max(cap, static_cast<int>(std::lround(levels[c] * static_cast<float>(most))));
            const int x = left + static_cast<int>(col0 + c) * cw;
            ui.rect(x, y_base - hgt, cw, hgt, hue, 0, solid ? 0.55f : 0.28f);
            ui.rect(x, y_base - hgt, cw, cap, hue, 0, 1.0f);
            // (a step up or down from the stretch before: the line goes along it too)
            if (c > 0 && levels[c - 1] >= 0) {
                const int prev = std::max(cap, static_cast<int>(std::lround(levels[c - 1] * static_cast<float>(most))));
                if (prev != hgt) ui.rect(x, y_base - std::max(prev, hgt), cap, std::abs(prev - hgt) + cap, hue, 0, 1.0f);
            }
        }
    };
    for (size_t l = 0; l < v.lane_levels.size(); ++l) lane(v.tl_row + static_cast<u32>(l), v.lane_col, v.lane_levels[l], k.accent, false);
    if (!v.heap_levels.empty() && v.heap_row) {
        static const float kHeap[4] = {0.62f, 0.48f, 0.86f, 1};
        lane(v.heap_row - 1, v.heap_col, v.heap_levels, kHeap, true);
    }
    // The words in the interface's face: one that follows another on its
    // row straight after it (the face is narrower than the cells).
    {
        const u32* last_row = nullptr;
        u32 last_end = 0;
        int last_px = 0;
        for (const ProfView::Word& w : v.words) {
            const float* ink = w.tone == 1 ? k.muted : w.tone == 2 ? k.accent : k.fg;
            const int y = top + static_cast<int>(w.row) * ch;
            const u32 end = w.col + width_of(w.text);
            int x = left + static_cast<int>(w.col) * cw;
            if (w.right) x = left + static_cast<int>(end) * cw - ui.text_w(w.text, label_pt, w.bold);
            else if (last_row && *last_row == w.row && last_end == w.col) x = last_px;
            const int most = std::max(0, clip_x1 - x);
            last_px = x + ui.text(x, y, ch, w.text, label_pt, ink, w.bold, most);
            last_row = &w.row, last_end = end;
        }
    }
    // The list's bars: each function's own time, on a faint track.
    if (v.bar_w)
        for (const auto& [row, share] : v.list_bars) {
            const int x = left + static_cast<int>(v.bar_col) * cw, full = static_cast<int>(v.bar_w) * cw;
            const int bh = std::max(3 * gap, ch * 2 / 5), y = top + static_cast<int>(row) * ch + (ch - bh) / 2;
            ui.rect(x, y, full, bh, k.muted, 1.5f * scale, 0.16f);
            float fill[4];
            mixed(fill, share >= 0 ? kOwn : kLib, 0.85f);
            const int w = std::max(gap * 2, static_cast<int>(std::lround(std::fabs(share) * static_cast<float>(full))));
            ui.rect(x, y, w, bh, fill, 1.5f * scale);
        }
    ui.unclip();
}

}  // namespace

// Draws the profile tabs in front in their panes: over the pane's text
// area, a box with the heading, the flame graph and the list of
// functions, and a box for each colour of frame on top of it.
void ProfileFeature::prof_layout(FrameDesc& fd) {
    if (!profui_) return;
    ProfUi& u = *profui_;
    const TabLooks tl = panels_.tab_looks();
    const Theme& theme = *tl.theme;
    const float scale = tl.scale;
    UiPaint* const ui = frame_.painter();
    Font& font = *tl.font;
    const int cw = font.cell_w(), ch = font.cell_h();
    make_colours(theme, u.tones);
    make_diff_colours(theme, u.diff_tones);
    for (const auto& [pane, doc] : layout_.front_splits()) {
        if (!doc->prof || fd.popup_count >= std::size(fd.popups)) continue;
        ProfView& v = *doc->prof;
        if (v.narrow_due) prof_narrow(v);
        const Profile& p = *v.p;
        const SplitBox sb = layout_.split_box(pane);
        const int x = sb.x0, y = sb.text_y, w = sb.x1 - sb.x0, h = sb.y1 - sb.text_y;
        if (w < cw * 20 || h < ch * 8) continue;
        const u32 cols = static_cast<u32>(w / cw), rows = static_cast<u32>(h / ch);
        v.x = x, v.y = y, v.cols = cols, v.rows = rows;
        v.pad_x = (w - static_cast<int>(cols) * cw) / 2;
        v.pad_y = (h - static_cast<int>(rows) * ch) / 2;

        if (v.relations && (v.rel_of != v.chosen() || v.rel_thread != v.thread)) prof_relations(v);
        u64 key = kFnvStart;
        auto mix = [&](u64 k) { key = fnv1a_step(key, k); };
        mix(cols), mix(rows), mix(font.generation()), mix(v.zoom), mix(static_cast<u64>(v.hover + 1)), mix(v.sel), mix(v.top), mix(v.shift), mix(static_cast<u64>(v.thread + 1));
        mix(v.bottom_up), mix(v.relations), mix(v.rel_sel), mix(v.rel_top), mix(v.rel_of), mix(v.dsel), mix(v.dtop);
        mix(std::bit_cast<u64>(v.t0)), mix(std::bit_cast<u64>(v.t1)), mix(v.move_end), mix(v.focus);
        const bool paint = ui && ui->ok();  // (the graph, the lanes and the bars drawn in pixels, over the cells: prof_paint)
        mix(paint);
        if (key != v.key) {
            v.key = key;
            v.box.resize(cols, rows);
            v.hits.clear();
            v.boxes.clear();
            v.lane_levels.clear();
            v.heap_levels.clear();
            v.list_bars.clear();
            v.words.clear();
            v.bar_w = 0;
            TextBox& box = v.box;
            // (Painted, words that are not code nor numbers in a column are
            // drawn in the interface's face: prof_paint.)
            auto say = [&](u32 r, u32 col, std::string_view t, u32 ink, u32 style = 0, bool right = false) -> u32 {
                if (!paint || r >= box.rows || col >= box.cols) return box.put(font, r, col, t, ink, style);
                v.words.push_back({r, col, std::string(t), static_cast<u8>(ink == kInkMuted ? 1 : ink == kInkAccent ? 2 : 0), style == Font::kBold, right});
                return std::min<u32>(box.cols, col + width_of(t));
            };

            // The heading: what ran, where, and how much was seen.
            u32 c = say(0, 1, short_path(p.program), 0, Font::kBold);
            if (!p.args.empty()) c = say(0, c + 1, clip(p.args, cols > c + 30 ? cols - c - 30 : 1), kInkMuted);
            const std::string where = p.backend + (p.host.empty() ? "" : " on " + hop_label(p.host)) + " \xC2\xB7 " + p.when;
            if (c + width_of(where) + 3 < cols) say(0, cols - width_of(where) - 1, where, kInkMuted, 0, true);
            char sum[160];
            if (p.kind == "memory")  // (bytes first touched, from the faults that touched them)
                std::snprintf(sum, sizeof sum, "%s new \xC2\xB7 %s faults \xC2\xB7 %u thread%s", size_text(p.weight).c_str(), with_commas(p.samples).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else if (p.kind == "allocations" || p.kind == "held")  // (bytes, from the allocations sampled)
                std::snprintf(sum, sizeof sum, "%s %s \xC2\xB7 %s sampled", size_text(p.weight).c_str(), p.kind == "held" ? "held at the end" : "allocated", with_commas(p.samples).c_str());
            else if (p.kind == "heap")  // (massif's, heaptrack's: what was allocated at the heap's peak)
                std::snprintf(sum, sizeof sum, "%s in use at the peak \xC2\xB7 from %s", size_text(p.weight).c_str(), p.backend.c_str());
            else if (p.kind == "build")  // (the time traces' spans, ninja's steps: each lane a file compiled, or a job)
                std::snprintf(sum, sizeof sum, "%s of work \xC2\xB7 over %s \xC2\xB7 %u lane%s", time_text(static_cast<double>(p.weight)).c_str(), time_text(p.seconds * 1e9).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else if (p.kind == "imports")  // (python -X importtime's: each module a sample)
                std::snprintf(sum, sizeof sum, "%s modules imported \xC2\xB7 %s", with_commas(p.samples).c_str(), time_text(static_cast<double>(p.weight)).c_str());
            else if (p.unit == "instructions")  // (callgrind's)
                std::snprintf(sum, sizeof sum, "%s instructions", with_commas(p.weight).c_str());
            else if (p.kind == "gpu")  // (a rocpd trace: each kernel dispatch and memory copy a sample, weighing its time)
                std::snprintf(sum, sizeof sum, "%s dispatch%s and copies \xC2\xB7 %s on the GPU \xC2\xB7 %u lane%s", with_commas(p.samples).c_str(), p.samples == 1 ? "" : "es", time_text(static_cast<double>(p.weight)).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else if (p.kind == "trace")  // (a range of a trace: each span's own time in it)
                std::snprintf(sum, sizeof sum, "%s spans \xC2\xB7 %s of them in %s \xC2\xB7 %u track%s", with_commas(p.samples).c_str(), time_text(static_cast<double>(p.weight)).c_str(), time_text(p.seconds * 1e9).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else if (p.kind == "gpucycles" && !p.isa)  // (Proton's instrumented kernels: each core's cycles in a scope of theirs)
                std::snprintf(sum, sizeof sum, "%s cycles \xC2\xB7 %u GPU%s", with_commas(p.weight).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else if (p.kind == "gpucycles")  // (a thread trace's stats: each instruction's cycles)
                std::snprintf(sum, sizeof sum, "%s cycles over %s instructions \xC2\xB7 thread trace", with_commas(p.weight).c_str(), with_commas(p.samples).c_str());
            else if (p.kind == "gpusamples" && p.seconds <= 0)  // (not said when they were taken)
                std::snprintf(sum, sizeof sum, "%s PC samples \xC2\xB7 %u GPU%s", with_commas(p.samples).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else if (p.kind == "gpusamples")  // (rocprofv3's PC samples: each where a kernel was)
                std::snprintf(sum, sizeof sum, "%s PC samples \xC2\xB7 %s \xC2\xB7 %u GPU%s", with_commas(p.samples).c_str(), time_text(p.seconds * 1e9).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else if (p.kind == "waiting")
                std::snprintf(sum, sizeof sum, "%s waited \xC2\xB7 %s waits \xC2\xB7 %u thread%s", time_text(static_cast<double>(p.weight)).c_str(), with_commas(p.samples).c_str(), p.threads, p.threads == 1 ? "" : "s");
            else
                std::snprintf(sum, sizeof sum, "%s samples \xC2\xB7 %s \xC2\xB7 %u thread%s", with_commas(p.samples).c_str(), time_text(p.seconds * 1e9).c_str(), p.threads, p.threads == 1 ? "" : "s");
            v.sum = sum;
            c = say(1, 1, sum, kInkMuted);
            if (v.thread >= 0) c = say(1, c, " \xC2\xB7 " + v.root_name() + " " + percent(v.whole, p.weight), 0);
            if (v.bottom_up) c = say(1, c, " \xC2\xB7 bottom-up", 0);
            if (v.t0 >= 0) {
                char stretch[96];
                std::snprintf(stretch, sizeof stretch, " \xC2\xB7 %.2f\xE2\x80\x93%.2f s of %.2f", v.t0, v.t1, v.full->seconds);
                c = say(1, c, stretch, 0);
                const char* const keys = v.move_end ? " (\xE2\x86\x90 \xE2\x86\x92 move its end, o its start)" : " (\xE2\x86\x90 \xE2\x86\x92 move its start, o its end)";
                if (c + width_of(keys) + 1 < cols) c = say(1, c, keys, kInkMuted);
            }
            if (v.base) {
                c = say(1, c, " \xC2\xB7 compared with " + v.base->when + (v.base->program != p.program ? " (" + short_path(v.base->program) + ")" : std::string()), 0);
                if (v.diff && v.diff->comparable) c = say(1, c, ": " + diff_headline(*v.diff), 0, Font::kBold);
            }
            // The note after it, or on a row of its own when it would be cut
            // short there (a program not installed, said in full).
            const bool note_row = !p.note.empty() && c + 3 + width_of(p.note) + 1 > cols;
            if (note_row) put(box, font, 2, 1, clip(p.note, cols > 2 ? cols - 2 : 1), ink::kWarning);
            else if (!p.note.empty()) put(box, font, 1, c + 3, clip(p.note, cols > c + 4 ? cols - c - 4 : 1), ink::kWarning);
            const u32 above = note_row ? 4 : 3;  // (the rows above the timeline: the crumbs the last of them)

            // The timeline: a lane for each thread (the heaviest few), how much
            // it ran in each stretch of time, the stretch chosen lit.
            const u32 name_w = std::min<u32>(16, cols / 5);
            v.tl_col = name_w + 2;
            v.tl_cols = cols > v.tl_col + 2 ? cols - v.tl_col - 1 : 1;
            v.lanes.update(v.full, v.tl_cols);
            const ProfRows at = prof_rows(rows, above, v.diff ? 0 : static_cast<u32>(v.lanes.ids.size()), !v.diff && !v.lanes.heap.empty());
            v.tl_rows = at.lanes;
            static const char* const kLevel[] = {"\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87", "\xE2\x96\x88"};
            if (v.tl_rows) {
                const double span = v.tl_span = v.lanes.span;
                v.tl_row = above - 1;  // (the crumbs go under the lanes, over the graph they are of)
                v.lane_col = v.tl_col;
                for (u32 l = 0; l < v.tl_rows; ++l) {
                    const u32 r = v.tl_row + l;
                    say(r, 1, clip(v.full->by_thread[l].name, name_w), kInkMuted);
                    const std::vector<u64>& lane = v.lanes.lanes[l];
                    const u64 most = v.lanes.most[l];
                    if (paint) v.lane_levels.emplace_back(v.tl_cols, -1.0f);
                    for (u32 b = 0; b < v.tl_cols; ++b) {
                        const u64 ran = lane[b];
                        if (paint) {  // (a bar as tall as it ran, drawn over the cells)
                            if (ran && most) v.lane_levels.back()[b] = static_cast<float>(static_cast<double>(ran) / static_cast<double>(most));
                        } else if (!ran) box.put(font, r, v.tl_col + b, "\xC2\xB7", kInkMuted);  // (not running)
                        else box.put(font, r, v.tl_col + b, level_block(static_cast<int>((ran * 8 + most - 1) / most)), kInkAccent);
                        const double b0 = static_cast<double>(b) / static_cast<double>(v.tl_cols) * span, b1 = static_cast<double>(b + 1) / static_cast<double>(v.tl_cols) * span;
                        if (v.t0 >= 0 && b1 > v.t0 && b0 <= v.t1) box.cells[static_cast<size_t>(r) * cols + v.tl_col + b] |= kCellSelected;
                    }
                }
            }

            // The memory lane: the heap in use over time (a heap profile's),
            // each column the most in use in its stretch, the peak the lane's height.
            v.heap_row = 0;
            if (at.heap) {
                const std::vector<u64>& most = v.lanes.heap;
                const u64 peak = v.lanes.heap_peak;
                const u32 r = above - 1 + v.tl_rows;
                v.heap_row = r + 1;
                char text[48];
                std::snprintf(text, sizeof text, "heap %.1f MB", static_cast<double>(peak) / 1048576.0);
                say(r, 1, clip(text, name_w), kInkMuted);
                if (paint) v.heap_col = v.tl_col, v.heap_levels.assign(most.size(), -1.0f);
                for (u32 b = 0; b < most.size(); ++b) {
                    if (paint) {
                        if (most[b]) v.heap_levels[b] = static_cast<float>(static_cast<double>(most[b]) / static_cast<double>(peak));
                    } else if (!most[b]) box.put(font, r, v.tl_col + b, "\xC2\xB7", kInkMuted);
                    else box.put(font, r, v.tl_col + b, kLevel[std::min<u64>(7, (most[b] * 8 + peak - 1) / peak - 1)], kInkAccent);
                }
            }

            // Where in the graph the view is: the frames above the one zoomed into.
            const u32 crumb_row = at.crumb;  // (right over the flame graph)
            {
                std::vector<u32> path;
                for (u32 n = v.zoom; n != v.root; n = p.nodes[n].parent) path.push_back(n);
                std::string crumbs = v.root_name();
                for (size_t k = path.size(); k-- > 0;) crumbs += " \xE2\x80\xBA " + std::string(short_name(p, p.funcs[p.nodes[path[k]].func]));
                c = say(crumb_row, 1, clip(crumbs, cols / 2), v.zoom != v.root ? 0 : kInkMuted);
                if (v.focus != ~0u) c = say(crumb_row, c, clip(" \xC2\xB7 every path to " + short_name(p, p.funcs[v.focus]) + ", merged", cols / 2), 0);
                if (v.zoom != v.root) say(crumb_row, c + 2, "Esc: zoom out", kInkMuted);
                else if (v.focus != ~0u) say(crumb_row, c + 2, "Esc: the whole graph", kInkMuted);
            }

            // The flame graph: the root at the bottom, each function above
            // what called it, as wide as its share of the time.
            // The frames a cell wide or more, by depth: as many rows as the deepest of them needs.
            struct Item {
                u32 node;
                double x0, x1;
            };
            std::vector<Item> placed;
            u32 levels = static_cast<u32>(v.depth[v.zoom]) + 1;
            {
                std::vector<Item> todo{{v.zoom, 0.0, static_cast<double>(cols)}};
                while (!todo.empty()) {
                    const Item it = todo.back();
                    todo.pop_back();
                    if (it.x1 - it.x0 < 0.999 || std::lround(it.x1) <= std::lround(it.x0)) continue;  // (narrower than a cell: so is all it called)
                    placed.push_back(it);
                    levels = std::max<u32>(levels, static_cast<u32>(v.depth[it.node]) + 1);
                    const ProfileNode& n = p.nodes[it.node];
                    double from = it.x0;
                    for (const u32 k : n.kids) {
                        const double wk = n.total ? (it.x1 - it.x0) * static_cast<double>(p.nodes[k].total) / static_cast<double>(n.total) : 0;
                        todo.push_back({k, from, from + wk});
                        from += wk;
                    }
                }
            }
            v.flame_rows = std::min(levels, at.room);
            v.flame_row = at.flame;
            v.levels = levels;
            if (v.shift_zoom != v.zoom) v.shift_zoom = v.zoom, v.shift_auto = true;
            if (v.shift_auto) {  // (a graph too deep for its rows: the trunk under what it branches into scrolled away)
                u32 n = v.zoom;
                for (;;) {
                    const ProfileNode& here = p.nodes[n];
                    u32 big = ~0u;
                    for (const u32 k : here.kids)
                        if (big == ~0u || p.nodes[k].total > p.nodes[big].total) big = k;
                    if (big == ~0u || p.nodes[big].total * 20 < here.total * 19) break;  // (what branches, or spends its own time: kept)
                    n = big;
                }
                v.shift = v.depth[n];
            }
            v.shift = std::min<u32>(v.shift, levels > v.flame_rows ? levels - v.flame_rows : 0);
            if (const u32 hidden = levels - v.flame_rows; hidden && cols > 40) {  // (what is out of view, said: the wheel brings it)
                const u32 over = hidden - v.shift;
                std::string out = v.shift && over ? std::to_string(v.shift) + " below and " + std::to_string(over) + " above"
                                  : v.shift      ? std::to_string(v.shift) + " level" + (v.shift == 1 ? "" : "s") + " below"
                                                 : std::to_string(over) + " level" + (over == 1 ? "" : "s") + " above";
                out += " out of view (the wheel scrolls)";
                if (width_of(out) + 2 < cols / 2) say(crumb_row, cols - width_of(out) - 1, out, kInkMuted, 0, true);
            }
            const u32 bottom = v.flame_row + v.flame_rows - 1;  // the row of depth 0 (scrolled: shift levels pushed off the top)
            const u32 zoom_depth = v.depth[v.zoom];
            const u32 focus_func = v.chosen();
            std::vector<u32> last_end(rows, ~0u), last_layer(rows, ~0u);
            auto put_frame = [&](u32 node, u32 depth, u32 c0, u32 c1, bool ancestor, double fx0, double fx1) {
                const i64 row = static_cast<i64>(bottom) - static_cast<i64>(depth) + static_cast<i64>(v.shift);
                if (row < static_cast<i64>(v.flame_row) || row > static_cast<i64>(bottom) || c1 <= c0) return;
                const u32 r = static_cast<u32>(row);
                const ProfileFunc& f = p.funcs[p.nodes[node].func];
                u32 tone;
                // (Compared, colour says how a frame moved: only the one under the mouse is lit.)
                if (static_cast<int>(node) == v.hover || (!v.diff && node != 0 && p.nodes[node].func == focus_func)) tone = kFocusTone;
                else if (v.diff) tone = diff_tone(v.diff->node_before[node], p.weight ? static_cast<double>(p.nodes[node].total) / static_cast<double>(p.weight) : 0);
                else if (ancestor || !f.own) tone = 1 + kOwnTones + fnv1a32(f.name) % kLibTones;
                else tone = 1 + fnv1a32(f.name) % kOwnTones;
                const bool touching = last_end[r] == c0 && last_layer[r] == tone;
                if (v.diff && touching && c1 - c0 >= 2) ++c0;  // (compared, the tones mean something: a gap between two of one tone instead)
                if (!v.diff && tone != kFocusTone && touching)  // (two side by side of one tone would run into one)
                    tone = tone <= kOwnTones ? 1 + tone % kOwnTones : 1 + kOwnTones + (tone - kOwnTones) % kLibTones;
                last_end[r] = c1;
                last_layer[r] = tone;
                const std::string label = node == v.root ? v.root_name() : short_name(p, f);
                if (paint) {  // (drawn in pixels, at its exact width: prof_paint)
                    using B = ProfView;
                    B::BoxKind kind = ancestor ? B::kAncestor : f.own ? B::kOwn : B::kLib;
                    if (node == 0) kind = B::kAncestor;  // (the root: every sample, nobody's code)
                    if (!v.diff && node != 0 && p.nodes[node].func == focus_func) kind = B::kFocus;
                    if (v.diff) kind = static_cast<B::BoxKind>(B::kDiff1 + std::clamp<u32>(diff_tone(v.diff->node_before[node], p.weight ? static_cast<double>(p.nodes[node].total) / static_cast<double>(p.weight) : 0), 1, 5) - 1);
                    const ProfileNode& pn = p.nodes[node];
                    const float heat = pn.total ? static_cast<float>(static_cast<double>(pn.self) / static_cast<double>(pn.total)) : 0;
                    v.boxes.push_back({r, fx0, fx1, node, kind, heat, label, f.own && !ancestor && node != 0});
                    v.hits.push_back({r, c0, c1, node, fx0, fx1});
                    return;
                }
                TextBox& l = v.box;
                if (c1 - c0 >= 4) l.put(font, r, c0 + 1, clip(label, c1 - c0 - 2), 0);
                for (u32 k = c0; k < c1 && k < cols; ++k) l.cells[static_cast<size_t>(r) * cols + k] |= kCellSelected | tone << kCellDecoShift;
                v.hits.push_back({r, c0, c1, node, static_cast<double>(c0), static_cast<double>(c1)});
            };
            // Above the frame zoomed into: what led to it, across the whole width.
            for (u32 n = v.zoom, d = zoom_depth; n != v.root;) {
                n = p.nodes[n].parent;
                --d;
                put_frame(n, d, 0, cols, true, 0.0, static_cast<double>(cols));
            }
            // It and what it called, by their share of its time.
            std::ranges::sort(placed, [](const Item& a, const Item& b) { return a.x0 < b.x0; });  // (left to right: neighbours of one tone are told apart)
            for (const Item& it : placed) put_frame(it.node, v.depth[it.node], static_cast<u32>(std::lround(it.x0)), static_cast<u32>(std::lround(it.x1)), false, it.x0, it.x1);

            // The functions, the heaviest by their own time first.
            v.list_row = bottom + 2;
            const u32 head = v.list_row;
            v.list_row = head + 1;
            v.list_rows = rows > v.list_row + 1 ? rows - v.list_row - 1 : 0;
            const u32 n = static_cast<u32>(v.order.size());
            v.sel = n ? std::min(v.sel, n - 1) : 0;
            if (v.sel < v.top) v.top = v.sel;
            if (v.list_rows && v.sel >= v.top + v.list_rows) v.top = v.sel - v.list_rows + 1;
            v.top = std::min(v.top, n > v.list_rows ? n - v.list_rows : 0);
            const u32 src_w = std::min<u32>(36, cols / 4), name_col = 16;
            // (The source column given up before a function's name is cut short: a narrow tab, a split.)
            const u32 src_col = cols > src_w + name_col + 26 ? cols - src_w - 1 : cols;
            // (Filtered: what by, and how many of them are listed.)
            const auto filtered = [&](size_t of) { return v.filter.empty() ? std::string("Function") : std::format("{} of {} with \xE2\x80\x9C{}\xE2\x80\x9D (Esc: all)", v.diff ? v.diff->rows.size() : v.order.size(), of, v.filter); };
            if (v.diff) {  // compared: each function's own time (or share) before and after, the most changed first
                const ProfileDiff& df = *v.diff;
                const std::vector<ProfileDiff::Row>& dr = df.rows;
                const u32 nd = static_cast<u32>(dr.size());
                const double aw = static_cast<double>(df.weight_after);
                const u32 colw = df.by_share ? 7 : 9;  // (a column's width: "40%", or "720 ms")
                auto said = [&](double f) { return df.by_share ? share_text(f) : amount_text(f * aw, df.unit); };
                auto moved_by = [&](double d) { return df.by_share ? change_text(d) : amount_text(d * aw, df.unit, true); };
                if (head < rows) {
                    say(head, 1, "Before", kInkMuted);
                    say(head, colw + 2, "After", kInkMuted);
                    say(head, 2 * colw + 3, "Change", kInkMuted);
                    const u32 fc = say(head, 3 * colw + 5, filtered(v.diff_all->rows.size()), kInkMuted);
                    const std::string how = df.by_share ? "each one's share of its whole" + std::string(df.comparable ? " (s: by time)" : "") : "by time (s: by share)";
                    if (fc + width_of(how) + 4 < cols) say(head, cols - width_of(how) - 1, how, kInkMuted, 0, true);
                }
                v.dsel = nd ? std::min(v.dsel, nd - 1) : 0;
                if (v.dsel < v.dtop) v.dtop = v.dsel;
                if (v.list_rows && v.dsel >= v.dtop + v.list_rows) v.dtop = v.dsel - v.list_rows + 1;
                v.dtop = std::min(v.dtop, nd > v.list_rows ? nd - v.list_rows : 0);
                for (u32 k = 0; k < v.list_rows && v.dtop + k < nd; ++k) {
                    const u32 r = v.list_row + k;
                    const ProfileDiff::Row& row = dr[v.dtop + k];
                    const std::string b = said(row.self_before), a = said(row.self_after), moved = moved_by(row.self_after - row.self_before);
                    box.put(font, r, colw - std::min<u32>(colw, width_of(b)), b, kInkMuted);
                    box.put(font, r, 2 * colw + 1 - std::min<u32>(2 * colw + 1, width_of(a)), a, 0);
                    const u32 ink = row.self_after > row.self_before + 0.0005 ? kInkDiagnostic : row.self_after + 0.0005 < row.self_before ? kInkAccent : kInkMuted;
                    box.put(font, r, 3 * colw + 2 - std::min<u32>(3 * colw + 2, width_of(moved)), moved, ink);
                    const std::string name = row.func == ~0u ? short_symbol_name(row.name) + "  (gone)" : short_symbol_name(row.name);
                    box.put(font, r, 3 * colw + 5, clip(name, cols > 3 * colw + 7 ? cols - 3 * colw - 7 : 1), row.func == ~0u ? kInkMuted : 0);
                    if (v.dtop + k == v.dsel) box.select_row(r);
                }
            } else if (v.relations) {  // the chosen function's callers, then its callees, in place of the list
                const u32 nr = static_cast<u32>(v.rel.size());
                const std::string of = v.rel_of < p.funcs.size() ? short_name(p, p.funcs[v.rel_of]) : std::string();
                if (head < rows) box.put(font, head, 2, clip("Callers and callees of " + of, cols > 4 ? cols - 4 : 1), kInkMuted);
                if (v.rel_sel < v.rel_top) v.rel_top = v.rel_sel;
                if (v.list_rows && v.rel_sel >= v.rel_top + v.list_rows) v.rel_top = v.rel_sel - v.list_rows + 1;
                v.rel_top = std::min(v.rel_top, nr > v.list_rows ? nr - v.list_rows : 0);
                for (u32 k = 0; k < v.list_rows && v.rel_top + k < nr; ++k) {
                    const u32 r = v.list_row + k;
                    const ProfView::Rel& rx = v.rel[v.rel_top + k];
                    if (rx.kind == 0) {
                        box.put(font, r, 2, rx.func == 1 ? "Called by" : "Calls", kInkMuted, Font::kBold);
                        continue;
                    }
                    const ProfileFunc& f = p.funcs[rx.func];
                    const std::string wt = percent(rx.weight, v.whole);
                    box.put(font, r, 7 - std::min<u32>(7, width_of(wt)), wt, f.own ? kInkAccent : 0);
                    box.put(font, r, name_col, clip(short_symbol_name(f.name), src_col > name_col + 2 ? src_col - name_col - 2 : 1), f.own ? 0 : kInkMuted);
                    if (src_col < cols && !f.file.empty()) box.put(font, r, src_col, clip(short_path(f.file) + ":" + std::to_string(f.line), src_w), kInkMuted);
                    if (v.rel_top + k == v.rel_sel) box.select_row(r);
                }
            }
            // (Drawn in pixels: a bar for each function's own time, after
            // its numbers, as long as its share of the heaviest's.)
            const u32 bar_w = paint && src_col > 16 + 12 + 30 ? std::min<u32>(12, cols / 10) : 0;
            const u32 fn_col = name_col + (bar_w ? bar_w + 2 : 0);
            v.bar_col = name_col, v.bar_w = bar_w;
            if (!v.relations && !v.diff && head < rows) {
                say(head, 2, "Self", kInkMuted, 0, true);
                say(head, 9, "Total", kInkMuted, 0, true);
                say(head, fn_col, clip(filtered(v.unfiltered), src_col > fn_col + 2 ? src_col - fn_col - 2 : 1), kInkMuted);
                if (src_col < cols) say(head, src_col, "Source", kInkMuted);
            }
            const u64 heaviest = std::max<u64>(1, v.heaviest);
            for (u32 k = 0; !v.relations && !v.diff && k < v.list_rows && v.top + k < n; ++k) {
                const u32 r = v.list_row + k;
                const u32 fi = v.order[v.top + k];
                const ProfileFunc& f = p.funcs[fi];
                const u64 f_self = v.self(fi), f_total = v.total(fi);
                const std::string self = percent(f_self, v.whole), total = percent(f_total, v.whole);
                box.put(font, r, 7 - std::min<u32>(7, width_of(self)), self, f.own && f_self ? kInkAccent : f_self ? 0 : kInkMuted, f.own && f_self ? Font::kBold : 0);
                box.put(font, r, 14 - std::min<u32>(14, width_of(total)), total, kInkMuted);
                if (bar_w && f_self) v.list_bars.push_back({r, static_cast<float>(static_cast<double>(f_self) / static_cast<double>(heaviest)) * (f.own ? 1.0f : -1.0f)});  // (negative: a library's)
                box.put(font, r, fn_col, clip(short_symbol_name(f.name), src_col > fn_col + 2 ? src_col - fn_col - 2 : 1), f.own ? 0 : kInkMuted);
                if (src_col < cols && !f.file.empty()) box.put(font, r, src_col, clip(short_path(f.file) + ":" + std::to_string(f.line), src_w), kInkMuted);
                if (v.top + k == v.sel) box.select_row(r);
            }
            // The last line: what the mouse is over, or the function chosen.
            if (rows > 1) {
                std::string about;
                const ProfileFunc* f = nullptr;
                u64 total = 0, self = 0;
                if (v.hover >= 0) {
                    const ProfileNode& hn = p.nodes[static_cast<u32>(v.hover)];
                    f = &p.funcs[hn.func];
                    total = hn.total, self = hn.self;
                } else if (focus_func != ~0u) {
                    f = &p.funcs[focus_func];
                    total = v.total(focus_func), self = v.self(focus_func);
                }
                if (f) {
                    about = f->name + "  \xC2\xB7  " + percent(total, v.whole) + " total, " + percent(self, v.whole) + " self";
                    if (!f->file.empty()) about += "  \xC2\xB7  " + short_path(f->file) + ":" + std::to_string(f->line) + "  \xC2\xB7  Enter: open source";
                }
                box.put(font, rows - 1, 1, clip(about, cols - 2), kInkMuted);
            }
        }

        // One box over the pane's text area: the frames are its lit cells,
        // each in its tone, as rounded boxes.
        const Look lk = tl.look;
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = x, q.y = y, q.w = w, q.h = h;
        q.pad_x = v.pad_x, q.pad_y = v.pad_y;
        q.cols = v.box.cols, q.rows = v.box.rows;
        q.cells = v.box.cells.data();
        q.border_px = 0;
        q.bg = theme.bg;
        q.tones = v.diff ? &u.diff_tones[0][0] : &u.tones[0][0];
        q.pill = std::max(2.0f, lk.pill * 0.5f);
        q.pill_dx = std::max(1.0f, std::round(scale));
        q.pill_dy = std::max(1.0f, std::round(scale));
        if (ui && ui->ok()) {
            ProfPaint k;
            std::copy(theme.bg, theme.bg + 4, k.bg);
            std::copy(theme.fg, theme.fg + 4, k.fg);
            std::copy(theme.palette[kInkMuted], theme.palette[kInkMuted] + 4, k.muted);
            std::copy(theme.palette[kInkAccent], theme.palette[kInkAccent] + 4, k.accent);
            k.dark = is_dark(theme.bg);
            const float label_pt = std::clamp(font.px() / std::max(scale, 0.5f) * 0.86f, 9.5f, 15.0f);
            paint_profile(*ui, v, k, cw, ch, scale, label_pt, fd.popup_count, x + w, y + h);
        }
    }
}

namespace {

// The profile tab in front of the pane under a point, and the cell the point is in.
}  // namespace

bool ProfileFeature::prof_hit(int px, int py, Pane** pane, Doc** doc, u32* row, u32* col) {
    for (const auto& [p, d] : layout_.front_splits()) {
        if (!d->prof) continue;
        const ProfView& v = *d->prof;
        const SplitBox sb = layout_.split_box(p);
        if (px < v.x || py < v.y || px >= sb.x1 || py >= sb.y1 || !v.cols) continue;
        Font& font = frame_.font();
        const int c = (px - v.x - v.pad_x) / font.cell_w(), r = (py - v.y - v.pad_y) / font.cell_h();
        if (c < 0 || r < 0 || static_cast<u32>(c) >= v.cols || static_cast<u32>(r) >= v.rows) return false;
        *pane = p;
        *doc = d;
        *row = static_cast<u32>(r);
        *col = static_cast<u32>(c);
        return true;
    }
    return false;
}

bool ProfileFeature::prof_mouse_motion(const SDL_MouseMotionEvent& m) {
    Pane* pane = nullptr;
    Doc* doc = nullptr;
    u32 row = 0, col = 0;
    int hover = -1;
    const float density = frame_.density();
    const bool over = prof_hit(static_cast<int>(m.x * density), static_cast<int>(m.y * density), &pane, &doc, &row, &col);
    for (const auto& [p, d] : layout_.front_splits()) {
        if (!d->prof) continue;
        ProfView& v = *d->prof;
        if (v.tl_drag) {  // (the stretch follows the mouse, anywhere across the tab)
            const int cw = frame_.font().cell_w();
            const int cx = (static_cast<int>(m.x * density) - v.x - v.pad_x) / std::max(1, cw);
            const double t = v.time_at(static_cast<u32>(std::max(0, cx)));
            v.t0 = std::min(v.tl_anchor, t), v.t1 = std::max(v.tl_anchor, t);
            v.key = 0;
            status_.redraw();
            continue;
        }
        hover = -1;
        if (over && pane == p) {
            const double fc = (m.x * density - v.x - v.pad_x) / std::max(1, frame_.font().cell_w());  // (the column, and how far into it: frames are drawn at their exact widths)
            for (const ProfView::Hit& h : v.hits)
                if (h.row == row && fc >= h.x0 && fc < h.x1) hover = static_cast<int>(h.node);
        }
        if (v.hover != hover) {
            v.hover = hover;
            status_.redraw();
        }
    }
    return over;
}

// Opens a function's source at its first line with time on it, or at its
// definition if that can be found above that line.
void ProfileFeature::prof_go_to(const Profile& p, u32 func) {
    const ProfileFunc& f = p.funcs[func];
    if (f.file.empty()) return;
    input_.remember_place();
    if (!docs_.open_file(f.file.c_str())) return;
    Doc& d = *docs_.front_doc();
    const u64 line = f.line ? f.line - 1 : 0;
    if (d.loading) {  // (on its way from another machine)
        d.goto_line = line;
        d.goto_col = 0;
        d.goto_utf16 = false;
        return;
    }
    const u64 at = prof_definition(d, f);
    d.ed.move_to(d.ed.buf.line_start(std::min<u64>(at, d.ed.buf.line_count() - 1)), false);
    docs_.cursor_shown();
    layout_.scroll_line_third(at);
}

bool ProfileFeature::prof_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    Doc* doc = nullptr;
    u32 row = 0, col = 0;
    const float density = frame_.density();
    if (!prof_hit(static_cast<int>(b.x * density), static_cast<int>(b.y * density), &pane, &doc, &row, &col)) return false;
    input_.keys_back(pane);
    ProfView& v = *doc->prof;
    const Profile& p = *v.p;
    status_.redraw();
    if (b.button != SDL_BUTTON_LEFT) return true;
    if (v.tl_rows && row >= v.tl_row && row < v.tl_row + v.tl_rows && col >= v.tl_col) {  // a stretch of the timeline, dragged out from here
        v.tl_drag = true;
        v.tl_anchor = v.t0 = v.t1 = v.time_at(col);
        v.key = 0;
        return true;
    }
    const double fc = (b.x * density - v.x - v.pad_x) / std::max(1, frame_.font().cell_w());
    for (const ProfView::Hit& h : v.hits)
        if (h.row == row && fc >= h.x0 && fc < h.x1) {
            // A frame: the graph zooms into it (or back out to it), and
            // its function is chosen in the list; twice opens its source.
            v.zoom = h.node;
            const u32 func = p.nodes[h.node].func;
            if (func != 0 && !v.choose(func) && !v.filter.empty() && !v.diff) {  // (one the filter leaves out: it goes)
                const u32 zoom = v.zoom;
                prof_filter(v, {});
                v.zoom = zoom;
                (void)v.choose(func);
            }
            if (v.diff)
                for (u32 k = 0; k < v.diff->rows.size(); ++k)
                    if (v.diff->rows[k].func == func) v.dsel = k;
            if (b.clicks >= 2 && h.node != 0) prof_go_to(p, func);
            return true;
        }
    if (v.diff && row >= v.list_row && row < v.list_row + v.list_rows) {  // compared: a change chosen; twice opens its source
        const u32 k = v.dtop + (row - v.list_row);
        if (k < v.diff->rows.size()) {
            v.dsel = k;
            v.pick_changed();
            if (b.clicks >= 2 && v.diff->rows[k].func != ~0u) prof_go_to(p, v.diff->rows[k].func);
        }
        return true;
    }
    if (v.relations && row >= v.list_row && row < v.list_row + v.list_rows) {  // a caller or a callee: chosen; twice, it is the function shown
        const u32 k = v.rel_top + (row - v.list_row);
        if (k < v.rel.size() && v.rel[k].kind != 0) {
            v.rel_sel = k;
            if (b.clicks >= 2)
                prof_relate(v, v.rel[k].func);
        }
        v.key = 0;
        return true;
    }
    if (row >= v.list_row && row < v.list_row + v.list_rows) {
        const u32 k = v.top + (row - v.list_row);
        if (k < v.order.size()) {
            v.sel = k;
            if (b.clicks >= 2) prof_go_to(p, v.order[k]);
        }
    }
    return true;
}

bool ProfileFeature::prof_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    Doc* doc = nullptr;
    u32 row = 0, col = 0;
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);  // (in pixels)
    if (!prof_hit(static_cast<int>(mx), static_cast<int>(my), &pane, &doc, &row, &col)) return false;
    ProfView& v = *doc->prof;
    const int by = static_cast<int>(std::lround(w.y * 3));
    if (row < v.list_row) {  // over the graph: a deep one scrolls
        v.shift = static_cast<u32>(std::max(0, static_cast<int>(v.shift) + by));
        v.shift_auto = false;
    } else {
        // (The list shown: the changes of two compared, a function's callers and callees, or the functions.)
        const bool compared = v.diff != nullptr, related = !compared && v.relations;
        u32 &top = compared ? v.dtop : related ? v.rel_top : v.top, &sel = compared ? v.dsel : related ? v.rel_sel : v.sel;
        const int n = static_cast<int>(compared ? v.diff->rows.size() : related ? v.rel.size() : v.order.size()), room = static_cast<int>(v.list_rows);
        top = static_cast<u32>(std::clamp(static_cast<int>(top) - by, 0, std::max(0, n - room)));
        if (sel < top) sel = top;
        if (room > 0 && sel >= top + static_cast<u32>(room)) sel = top + static_cast<u32>(room) - 1;
        if (compared) v.pick_changed();
    }
    status_.redraw();
    return true;
}

// The names listed narrowed to those with what is typed in them; the
// function chosen stays chosen if it is one.
void ProfileFeature::prof_filter(ProfView& v, const std::string& typed) {
    const u32 func = v.chosen(), zoom = v.zoom;
    v.filter = typed;
    if (v.diff) {
        v.keep_changed();
        v.dsel = v.dtop = 0;
    } else {
        prof_thread(v, v.thread);
        v.zoom = zoom;
        (void)v.choose(func);
    }
    v.key = 0;
    status_.redraw();
}

void ProfileFeature::prof_filter_ask(u64 tab) {
    const Doc* const d = docs_.find_doc(tab);
    if (!d || !d->prof) return;
    status_.ask("Functions with", d->prof->filter, [this, tab](const std::string& typed) -> std::string {
        Doc* const now = docs_.find_doc(tab);
        if (!now || !now->prof) return {};
        ProfView& v = *now->prof;
        const std::string was = v.filter;
        prof_filter(v, std::string(str_trim(typed)));
        if (v.diff) v.pick_changed();
        else v.relations = false;  // (the list is what is asked for)
        if (v.diff ? !v.diff->rows.empty() : !v.order.empty()) return {};
        prof_filter(v, was);
        return "No function has \"" + std::string(str_trim(typed)) + "\" in its name";
    });
    status_.find_ask_footer("Every word, in any case; nothing: all of them");
}

// A caller or a callee made the function shown (one the filter leaves out: the filter goes).
void ProfileFeature::prof_relate(ProfView& v, u32 func) {
    if (v.choose(func)) return;
    if (v.filter.empty()) return;
    prof_filter(v, {});
    (void)v.choose(func);
}

// b: the graph turned over; f: every path to the chosen function merged; v,
// o, Left and Right: a stretch of the timeline chosen; /: the list filtered.
bool ProfileFeature::prof_view_key(ProfView& v, const SDL_KeyboardEvent& k) {
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    switch (k.key) {
        case SDLK_B:
            if (shift) return false;
            prof_flip(v);
            return true;
        case SDLK_F: {
            if (shift) return false;
            const u32 func = v.chosen();
            if (func == ~0u) return true;
            v.focus = v.focus == func ? ~0u : func;  // (again: the whole graph)
            v.focused = v.flipped = nullptr;
            prof_regrow(v);
            return true;
        }
        case SDLK_SLASH: prof_filter_ask(docs_.front_doc()->id); return true;
        case SDLK_V:  // all of it, to be made smaller from its start; again: let go of
            if (shift) return false;
            if (v.t0 < 0 && (!v.tl_rows || v.tl_span <= 0)) return status_.notify(v.tl_span > 0 ? "No room for the timeline here: a taller split shows it" : "This profile has no timeline to choose a stretch of"), true;
            v.move_end = false;
            if (v.t0 < 0) v.t0 = 0, v.t1 = v.tl_span;
            else v.t0 = v.t1 = -1;
            v.narrow_due = true;
            return true;
        case SDLK_O:
            if (shift || v.t0 < 0) return false;
            v.move_end = !v.move_end;
            return true;
        case SDLK_LEFT:
        case SDLK_RIGHT: {
            if (v.t0 < 0 || !v.tl_cols || v.tl_span <= 0) return false;
            const double column = v.tl_span / static_cast<double>(v.tl_cols), by = (k.key == SDLK_LEFT ? -1 : 1) * (shift ? 10 : 1) * column;
            if (v.move_end) v.t1 = std::clamp(v.t1 + by, std::min(v.t0 + column, v.tl_span), v.tl_span);
            else v.t0 = std::clamp(v.t0 + by, 0.0, std::max(0.0, v.t1 - column));
            v.narrow_due = true;
            return true;
        }
        default: return false;
    }
}

bool ProfileFeature::prof_key(const SDL_KeyboardEvent& k) {
    if (!docs_.front_doc()->prof || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    ProfView& v = *docs_.front_doc()->prof;
    const Profile& p = *v.p;
    const u32 n = static_cast<u32>(v.order.size());
    if (v.diff) {  // compared: the list of changes
        const u32 nd = static_cast<u32>(v.diff->rows.size());
        auto pick = [&] { v.pick_changed(); };
        switch (k.key) {
            case SDLK_UP: v.dsel = v.dsel ? v.dsel - 1 : 0; pick(); break;
            case SDLK_DOWN: v.dsel = nd ? std::min(v.dsel + 1, nd - 1) : 0; pick(); break;
            case SDLK_PAGEUP: v.dsel = v.dsel > v.list_rows ? v.dsel - v.list_rows : 0; pick(); break;
            case SDLK_PAGEDOWN: v.dsel = nd ? std::min(v.dsel + std::max(1u, v.list_rows), nd - 1) : 0; pick(); break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (v.dsel < nd && v.diff->rows[v.dsel].func != ~0u) prof_go_to(p, v.diff->rows[v.dsel].func);
                break;
            case SDLK_SLASH: prof_filter_ask(docs_.front_doc()->id); return true;
            case SDLK_ESCAPE:
                if (!v.filter.empty()) {
                    prof_filter(v, {});
                    break;
                }
                if (v.zoom == v.root) return false;
                v.zoom = p.nodes[v.zoom].parent;
                break;
            case SDLK_SPACE: pick(); goto zoom;  // (below)
            case SDLK_S:  // by time, or by share
                if (!v.diff->comparable) return false;
                v.diff_all = std::make_shared<ProfileDiff>(diff_profiles(*v.base, *v.orig, !v.diff->by_share));
                v.keep_changed();
                v.key = 0;
                break;
            default: return false;
        }
        status_.redraw();
        return true;
    }
    if (prof_view_key(v, k)) {
        status_.redraw();
        return true;
    }
    if (k.key == SDLK_I && !(k.mod & SDL_KMOD_SHIFT) && !v.diff) {  // the chosen function's instructions, with their costs
        prof_insns();
        return true;
    }
    if (k.key == SDLK_C && !(k.mod & SDL_KMOD_SHIFT)) {  // the chosen function's callers and callees, or the functions again
        v.relations = !v.relations;
        if (v.relations) prof_relations(v);
        v.key = 0;
        status_.redraw();
        return true;
    }
    if (v.relations) {
        const u32 nr = static_cast<u32>(v.rel.size());
        auto step = [&](int by) {  // (over the headings)
            for (u32 at = v.rel_sel; nr;) {
                if ((by < 0 && at == 0) || (by > 0 && at + 1 >= nr)) break;
                at = static_cast<u32>(static_cast<int>(at) + by);
                if (v.rel[at].kind != 0) {
                    v.rel_sel = at;
                    break;
                }
            }
        };
        switch (k.key) {
            case SDLK_UP: step(-1); break;
            case SDLK_DOWN: step(1); break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:  // that one chosen: its callers and callees
                if (v.rel_sel < nr && v.rel[v.rel_sel].kind != 0)
                    prof_relate(v, v.rel[v.rel_sel].func);
                break;
            case SDLK_ESCAPE:
                if (v.zoom != v.root) {
                    v.zoom = p.nodes[v.zoom].parent;
                    break;
                }
                v.relations = false;
                break;
            case SDLK_SPACE: break;  // (below)
            default: return false;
        }
        if (k.key != SDLK_SPACE) {
            v.key = 0;
            status_.redraw();
            return true;
        }
    }
    switch (k.key) {
        case SDLK_UP: v.sel = v.sel ? v.sel - 1 : 0; break;
        case SDLK_DOWN: v.sel = n ? std::min(v.sel + 1, n - 1) : 0; break;
        case SDLK_PAGEUP: v.sel = v.sel > v.list_rows ? v.sel - v.list_rows : 0; break;
        case SDLK_PAGEDOWN: v.sel = n ? std::min(v.sel + std::max(1u, v.list_rows), n - 1) : 0; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (v.sel < n) prof_go_to(p, v.order[v.sel]);
            break;
        case SDLK_ESCAPE:
            if (!v.filter.empty()) {
                prof_filter(v, {});
                break;
            }
            if (v.zoom == v.root) {
                if (v.focus != ~0u) {  // (the function focused let go of: the whole graph)
                    v.focus = ~0u;
                    v.focused = v.flipped = nullptr;
                    prof_regrow(v);
                    break;
                }
                if (v.t0 < 0) return false;
                v.t0 = v.t1 = -1;  // (the stretch of time chosen let go of: all of it again)
                prof_narrow(v);
                break;
            }
            v.zoom = p.nodes[v.zoom].parent;
            break;
        case SDLK_SPACE:
        zoom: {  // the graph zooms into the chosen function: where it took the most time (in the graph shown)
            if (v.sel >= n) break;
            const u32 func = v.order[v.sel];
            u32 best = 0;
            for (u32 node = 1; node < p.nodes.size(); ++node)
                if (p.nodes[node].func == func && !v.is_root[node] && (best == 0 || p.nodes[node].total > p.nodes[best].total) && v.under_root(node)) best = node;
            if (best) v.zoom = v.zoom == best ? p.nodes[best].parent : best;  // (again: back out)
            break;
        }
        default: return false;
    }
    status_.redraw();
    return true;
}

// ---------------------------------------------------------------- inline performance labels

namespace {

// A line's time in the gutter's few cells: "1.24 s", "312 ms", "45 \xC2\xB5s".
std::string line_time(u64 ns) {
    const std::string s = time_text(static_cast<double>(ns));
    return s.substr(0, s.find(' ', s.find(' ') + 1));  // ("2 min 5 s" has no room there)
}

}  // namespace

// The line (from 0) a function's definition starts on: looking up from
// the first line with time on it for its name and a bracket after it;
// that line itself if there is none.
u64 ProfileFeature::prof_definition(const Doc& d, const ProfileFunc& f) const {
    const u64 lines = d.ed.buf.line_count();
    const u64 first = std::min<u64>(f.line ? f.line - 1 : 0, lines ? lines - 1 : 0);
    const std::string name = prof_bare_name(f.name);
    if (name.empty() || name.find_first_of(" ()[]") != std::string::npos) return first;
    for (u64 l = first + 1, looked = 0; l-- > 0 && looked < 400; ++looked) {
        const u64 a = d.ed.buf.line_start(l), b = d.ed.line_end(l);
        if (b - a > 4096) continue;
        const std::string text = d.ed.buf.text(a, b - a);
        for (size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
            const bool word_start = at == 0 || !(std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_');
            size_t after = at + name.size();
            if (after < text.size() && text[after] == '<') {  // (a template's arguments)
                int depth = 0;
                for (; after < text.size(); ++after) {
                    if (text[after] == '<') ++depth;
                    else if (text[after] == '>' && --depth == 0) {
                        ++after;
                        break;
                    }
                }
            }
            while (after < text.size() && text[after] == ' ') ++after;
            if (word_start && after < text.size() && text[after] == '(') return l;
        }
    }
    return first;
}

// A file's labels and its lines' times, as the profile shown has them: made
// when it, the text or the font changed (null: it has none in the file).
ProfileFeature::ProfNotes* ProfileFeature::prof_notes(const Doc& d) {
    if (!profui_ || !profui_->annotate || !profui_->shown || d.ed.path.empty() || d.loading) return nullptr;
    ProfUi& u = *profui_;
    const Profile& p = *u.shown;
    Font& font = frame_.font();
    ProfUi::Where& at = u.where[d.id];
    if (!at.known || at.raw != d.ed.path) {
        at.raw = d.ed.path;
        at.full = full_path(d.ed.path);
        const auto found = p.lines.find(at.full);
        at.lines = found == p.lines.end() ? nullptr : &found->second;
        at.known = true;
    }
    if (!at.lines) return nullptr;
    const std::string& path = at.full;
    ProfNotes& nt = u.notes[d.id];
    if (nt.rev != d.ed.revision() || nt.p != &p || nt.font != font.generation()) {
        nt.made = ++u.notes_made;
        const bool edited = nt.base_p == &p;  // (or may have been, before the font changed, or another profile was shown)
        nt.rev = d.ed.revision();
        nt.p = &p;
        nt.font = font.generation();
        nt.lines.clear();
        nt.kinds.clear();
        nt.hits.clear();
        nt.times.clear();
        const std::string text = d.ed.buf.text(0, d.ed.buf.size());
        if (nt.base_p != &p) nt.base_p = &p, nt.base = line_hashes(text);
        // (Where each line the profile names is now: none, for one changed.)
        std::vector<GitHunk> changes;
        if (edited) changes = diff_lines(nt.base, line_hashes(text));
        auto now_at = [&](u64 l) { return line_now(changes, l); };
        std::map<u64, std::pair<std::string, u32>> by_line;  // line -> text, ink
        std::map<u64, u64> hits;
        const u64 min_func = p.weight / 500, min_line = p.weight / 200;  // (0.2% and 0.5%)
        for (u32 fi = 1; fi < p.funcs.size(); ++fi) {
            const ProfileFunc& f = p.funcs[fi];
            if (f.file != path || f.total <= min_func) continue;
            ProfileFunc moved = f;  // (its first line with time, where the edits since have put it)
            if (!changes.empty() && f.line) {
                const i64 now = now_at(f.line - 1);
                if (now < 0) continue;
                moved.line = static_cast<u32>(now + 1);
            }
            const u64 l = prof_definition(d, moved);
            // (line_profiler's times hold what each line called, so they are
            // no shares of one whole: a function's time is said itself.)
            const bool lined = std::ranges::any_of(*at.lines, [](const auto& timed) { return timed.second.whole != 0; });
            std::string said = "\xE2\x97\x86 " + (lined ? line_time(f.total) : percent(f.total, p.weight) + " total");
            if (f.self && !lined) said += ", " + percent(f.self, p.weight) + " self";
            if (by_line.contains(l)) by_line[l].first = said + " \xC2\xB7 " + by_line[l].first;
            else by_line[l] = {said, kInkAccent};
        }
        for (const auto& [line, w] : *at.lines)  // (line_profiler's: each line's own time, for the gutter)
            if (const i64 now = !w.whole || line == 0 ? -1 : changes.empty() ? static_cast<i64>(line) - 1 : now_at(line - 1); now >= 0)
                nt.times.push_back({static_cast<u64>(now), line_time(w.self), static_cast<u32>(w.self * 2 > w.whole ? kInkDiagnostic : w.self * 10 > w.whole ? kInkDiagnostic + 1 : kInkMuted)});
        for (const auto& [line, w] : *at.lines) {
            // (line_profiler's: a line's share is of its function's time,
            // as each line's is with what it called.)
            const bool calls = !w.whole && w.self <= min_line && w.hits && w.total > min_line;  // (counted for what it calls: a GPU's kernels, each launched there)
            if ((w.self <= (w.whole ? w.whole / 200 : min_line) && !calls) || line == 0) continue;
            const i64 now = changes.empty() ? static_cast<i64>(line) - 1 : now_at(line - 1);
            if (now < 0) continue;  // (a line changed since: its time is no longer its)
            const u64 l = static_cast<u64>(now);
            std::string said = "\xE2\x97\x8F " + percent(calls ? w.total : w.self, w.whole ? w.whole : p.weight) + (calls ? " called here" : "");
            if (w.hits) {  // (line_profiler's: how often it ran)
                said += " \xC2\xB7 " + std::to_string(w.hits) + (w.hits == 1 ? " hit" : " hits");
                hits[l] = w.hits;
            }
            if (by_line.contains(l)) by_line[l].first += "  " + said;
            else by_line[l] = {said, static_cast<u32>((calls ? w.total : w.self) * 20 > (w.whole ? w.whole : p.weight) ? kInkDiagnostic + 1 : kInkMuted)};
        }
        for (const auto& [l, t] : by_line) {
            TextBox box;
            box.resize(std::min<u32>(width_of(t.first), 160), 1);
            box.put(font, 0, 0, t.first, t.second);  // (upright: the font's italic may be a script)
            nt.lines.push_back({l, std::move(box.cells)});
            nt.kinds.push_back(t.first.starts_with("\xE2\x97\x86") ? 'F' : 'L');
            nt.hits.push_back(hits.contains(l) ? hits[l] : 0);
        }
    }
    return &nt;
}

bool ProfileFeature::prof_line_times(const Doc& d) {
    const ProfNotes* const nt = prof_notes(d);
    return nt && !nt->times.empty();
}

std::string ProfileFeature::prof_line_time(const Doc& d, u64 line, u32* ink) {
    const ProfNotes* const nt = prof_notes(d);
    if (!nt) return {};
    const auto at = std::ranges::lower_bound(nt->times, line, {}, &ProfNotes::Time::line);
    if (at == nt->times.end() || at->line != line) return {};
    *ink = at->ink;
    return at->text;
}

u64 ProfileFeature::prof_line_gen(const Doc& d) {
    const ProfNotes* const nt = prof_notes(d);
    return nt && !nt->times.empty() ? nt->made : 0;
}

// Adds the times to each view of a file the profile shown has times in:
// after each function that took time, its share of it all and of its own;
// after a line that took much, its share. (One note to a line: a language
// server's or a script's goes first.)
void ProfileFeature::prof_marks(FrameDesc& fd) {
    if (!profui_) return;
    ProfUi& u = *profui_;
    if (!u.annotate || !u.shown) return;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || d->ed.path.empty() || d->loading) continue;
        const ProfNotes* const made = prof_notes(*d);
        if (!made) continue;
        const ProfNotes& nt = *made;
        if (nt.lines.empty()) continue;
        std::vector<GridNote>& notes = u.view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        const size_t had = notes.size();
        const u64 lines = d->ed.buf.line_count();
        for (const auto& [l, cells] : nt.lines) {
            if (l < g.top_line || l >= g.bottom() || l >= lines) continue;
            // (A line with a note of its own already, the cursor's blame or a
            // problem: the label after it, not left out.)
            const u64 start = d->ed.buf.line_start(l), end = d->ed.line_end(l);
            u64 col = d->ed.col_between(start, end) + 3;
            for (size_t k = 0; k < had; ++k)
                if (notes[k].after(l)) col = std::max<u64>(col, notes[k].col + notes[k].count + 3);
            notes.push_back({l, static_cast<u32>(col), cells.data(), static_cast<u32>(cells.size())});
        }
        g.notes = notes;
    }
}

const Profile* ProfileFeature::prof_build_times() const {
    const Profile* found = nullptr;
    layout_.each_tab([&](Doc& d, bool) {
        if (!found && d.prof && d.prof->orig && d.prof->orig->kind == "build") found = d.prof->orig.get();
    });
    return found;
}

void ProfileFeature::prof_show_func(u32 func) {
    if (!profui_ || !profui_->shown) return;
    prof_open(profui_->shown);
    ProfView* v = docs_.front_doc()->prof.get();
    if (!v) return;
    v->relations = false;
    prof_relate(*v, func);
    if (v->sel < v->top || v->sel >= v->top + 8) v->top = v->sel > 2 ? v->sel - 2 : 0;
    perf_.profile_changed();
    status_.redraw();
}

const Profile* ProfileFeature::prof_shown() const { return profui_ && profui_->annotate ? profui_->shown.get() : nullptr; }

// ---------------------------------------------------------------- for the tests

void ProfileFeature::prof_set(const std::string& what, const std::string& value) {
    ProfUi& u = *profui_;
    if (what == "program") u.program = full_path(value), u.matlab.clear(), u.program_given = true;
    else if (what == "args") u.args = value, u.args_given = true;
    else if (what == "input") u.input = value.empty() ? value : full_path(value);
    else if (what == "cwd") u.cwd = full_path(value), u.cwd_given = true;
    else if (what == "dwarf") u.dwarf = value == "on";
    else if (what == "annotate") u.annotate = value != "off";
    else if (what == "kind") {
        u.kind_chosen = true;
        u.kind = ProfileRequest::kTime;
        for (u8 k = 0; k < ProfileRequest::kKinds; ++k)
            if (value == kind_word(static_cast<ProfileRequest::Kind>(k))) u.kind = static_cast<ProfileRequest::Kind>(k);
    }
    perf_.profile_changed();
}

// The kind to record, once whether the program has the GPU's code is known:
// a HIP program's kernels (unless a kind was chosen), never the GPU's for
// another program.
void ProfileFeature::prof_kind_default() {
    ProfUi& u = *profui_;
    const int gpu_code = u.gpu_code.has;
    if (gpu_code == 0 && ProfileRequest::gpu(u.kind)) u.kind = ProfileRequest::kTime;  // (another program, without the GPU's code)
    if (gpu_code == 1 && !u.kind_chosen && u.kind < ProfileRequest::kGpuTrace) u.kind = ProfileRequest::kGpuTrace;  // (a HIP program's: its kernels, unless chosen)
}

bool ProfileFeature::prof_gpu_known() const {
    return profui_->gpu_code.has >= 0 && profui_->gpu_code.samples_known;  // (and what its GPU cannot record, looked at)
}

std::string ProfileFeature::prof_kind_word() const { return kind_word(profui_->kind); }

bool ProfileFeature::prof_busy() const {
    return profui_ && (profui_->job || profui_->finding_python || profui_->kept.busy > 0);
}

// What choosing a row of the Profile tab's sections does (profiles: those
// made and kept, as listed; threads: from 1, All threads first), for the tests.
bool ProfileFeature::prof_pick(const std::string& section, u32 n) {
    ProfUi& u = *profui_;
    for (u32 i = 0, seen = 0; i < u.rows.size(); ++i) {
        const ProfUi::Act a = u.rows[i].act;
        const bool in = section == "threads" ? a == ProfUi::kThread : section == "kind" ? a == ProfUi::kKind : section == "profiles" && (a == ProfUi::kOpen || a == ProfUi::kOpenKept);
        if (in && ++seen == std::max(1u, n)) {
            const bool was_open = status_.find_open();
            const int was = u.kind;
            prof_do(i);
            // (The kind's list: the one after the chosen picked, as Down and
            // Return would.)
            if (a == ProfUi::kKind && !was_open && status_.find_open() && python_program(prof_program())) {
                input_.find_set_rows(python_kind_items(u.kind), (python_kind_at(u.kind) + 1) % std::size(kPythonKinds));
                input_.find_accept();
            } else if (a == ProfUi::kKind && !was_open && status_.find_open()) {
                const int kinds = u.gpu_code.has == 1 ? 7 : 4;
                input_.find_set_rows(kind_items(kinds, was), static_cast<size_t>((was + 1) % kinds));
                input_.find_accept();
            }
            return true;
        }
    }
    return false;
}

void ProfileFeature::prof_toggle_labels() {
    profui_->annotate = !profui_->annotate;
    perf_.views_stale();
    perf_.profile_changed();
    status_.redraw();
}

// What the profiling shows, on one line: the recording's state, the
// profile in front (its heaviest functions, alphabetically, and which of
// them have their source), and the lines with times in the document in front.
std::string ProfileFeature::prof_dump() {
    ProfUi& u = *profui_;
    std::string out;
    if (u.job) out += "recording; ";
    if (!u.error.empty()) out += "failed: " + u.error + "; ";
    out += std::to_string(u.done.size()) + " profiles";
    if (u.shown) {
        const Profile& p = *u.shown;
        out += "; " + short_path(p.program) + (p.kind == "time" || p.kind.empty() ? "" : " (" + p.kind + ")") + " by " + p.backend + (p.host.empty() ? "" : " on " + hop_label(p.host)) + ", " + std::to_string(p.threads) + " thread";
        std::vector<std::string> hot;
        for (const u32 f : p.by_self())
            if (p.funcs[f].self * 10 >= p.weight && hot.size() < 4) hot.push_back(short_name(p, p.funcs[f]) + (p.funcs[f].file.empty() ? "" : "@" + short_path(p.funcs[f].file)));
        std::ranges::sort(hot);
        out += ", over 10%:";
        for (const std::string& h : hot) out += " " + h;
    }
    if (docs_.front_doc()->prof) {
        const ProfView& v = *docs_.front_doc()->prof;
        out += "; tab: zoom " + (v.zoom != v.root ? short_name(*v.p, v.p->funcs[v.p->nodes[v.zoom].func]) : v.root_name());
        if (v.thread >= 0 && !v.order.empty()) out += ", heaviest " + short_name(*v.p, v.p->funcs[v.order[0]]);
        if (v.heap_row) {  // (the memory lane: its points, and the most in use)
            u64 peak = 0;
            for (const Profile::HeapPoint& h : v.full->heap) peak = std::max(peak, h.bytes);
            out += ", memory lane " + std::to_string(v.full->heap.size()) + " points to " + std::to_string(peak) + " bytes";
        }
        if (v.t0 >= 0) {
            char stretch[64];
            std::snprintf(stretch, sizeof stretch, ", stretch %.2f-%.2f: %llu samples", v.t0, v.t1, static_cast<unsigned long long>(v.orig->samples));
            out += stretch;
            if (!v.order.empty()) out += ", heaviest " + short_name(*v.p, v.p->funcs[v.order[0]]);
        }
        if (v.diff) {  // (the functions that moved most, their own share before and after)
            const ProfileDiff& df = *v.diff;
            out += ", compared with " + v.base->when + (df.comparable ? " (" + diff_headline(df) + ")" : std::string()) + (df.by_share ? " by share:" : " by time:");
            const double aw = static_cast<double>(df.weight_after);
            auto said = [&](double f) { return df.by_share ? share_text(f) : amount_text(f * aw, df.unit); };
            for (size_t k = 0; k < df.rows.size() && k < 4; ++k) {
                const ProfileDiff::Row& row = df.rows[k];
                out += " " + std::string(prof_short_name(row.name)) + " " + said(row.self_before) + "\xE2\x86\x92" + said(row.self_after) + (row.func == ~0u ? " (gone)" : "");
            }
            if (v.dsel < df.rows.size() && (v.dsel || v.dtop)) out += ", chosen " + std::string(prof_short_name(df.rows[v.dsel].name)) + (v.dtop ? " from row " + std::to_string(v.dtop) : std::string());
            out += ", frames:";  // (the bottom row's, each with its tone)
            for (const u32 kid : v.p->nodes[v.root].kids) out += " " + short_name(*v.p, v.p->funcs[v.p->nodes[kid].func]) + "=" + std::to_string(diff_tone(v.diff->node_before[kid], v.p->weight ? static_cast<double>(v.p->nodes[kid].total) / static_cast<double>(v.p->weight) : 0));
        }
        if (v.bottom_up) {  // (the bottom row: where time was spent, each with its share)
            out += ", bottom-up:";
            for (const u32 kid : v.p->nodes[v.root].kids) out += " " + short_name(*v.p, v.p->funcs[v.p->nodes[kid].func]) + "=" + percent(v.p->nodes[kid].total, v.whole);
        }
        if (v.focus != ~0u) {  // (the function focused, and what it calls, each with its share)
            out += ", every path to " + short_name(*v.p, v.p->funcs[v.focus]);
            if (!v.bottom_up)
                for (const u32 top : v.p->nodes[v.root].kids) {
                    out += "=" + percent(v.p->nodes[top].total, v.whole) + ":";
                    for (const u32 kid : v.p->nodes[top].kids) out += " " + short_name(*v.p, v.p->funcs[v.p->nodes[kid].func]) + "=" + percent(v.p->nodes[kid].total, v.whole);
                }
        }
        if (!v.filter.empty() && !v.diff) {
            out += std::format(", with \"{}\" ({} of {}):", v.filter, v.order.size(), v.unfiltered);
            for (size_t f = 0; f < v.order.size() && f < 4; ++f) out += " " + short_name(*v.p, v.p->funcs[v.order[f]]);
        }
        if (v.relations) {
            out += ", of " + (v.rel_of < v.p->funcs.size() ? short_name(*v.p, v.p->funcs[v.rel_of]) : std::string("?")) + ":";
            for (const ProfView::Rel& rx : v.rel)
                out += rx.kind == 0 ? (rx.func == 1 ? " callers" : " | callees") : " " + short_name(*v.p, v.p->funcs[rx.func]) + "=" + percent(rx.weight, v.whole);
        }
    } else if (auto it = u.notes.find(docs_.front_doc()->id); it != u.notes.end()) {
        out += "; times on lines";
        for (size_t k = 0; k < it->second.lines.size(); ++k) {
            out += " " + std::to_string(it->second.lines[k].first + 1) + it->second.kinds[k];
            if (k < it->second.hits.size() && it->second.hits[k]) out += "x" + std::to_string(it->second.hits[k]);  // (ran so often)
        }
    }
    return out;
}

// The flame graph's levels in view, of how many (the tab in front).
std::string ProfileFeature::prof_levels() {
    if (!docs_.front_doc()->prof) return "no profile in front";
    const ProfView& v = *docs_.front_doc()->prof;
    return "levels " + std::to_string(v.shift + 1) + "-" + std::to_string(v.shift + std::min(v.flame_rows, v.levels)) + " of " + std::to_string(v.levels);
}

std::string ProfileFeature::prof_note(bool sum) {
    if (sum) return docs_.front_doc()->prof ? docs_.front_doc()->prof->sum : std::string("no profile in front");
    if (docs_.front_doc()->prof) return docs_.front_doc()->prof->p->note;
    return profui_->shown ? profui_->shown->note : std::string();
}

// "Measure the Profile tab's program's energy (RAPL)" (rapl.hpp): the
// program run five times under perf stat -a with the power PMU's energy
// counters, the machine idle for as long after, a page of joules, and the
// change from the last measurement of the same program. Its joules are kept
// at the commit too (rapl_metrics).
void ProfileFeature::prof_energy() {
    MeasureRun r;
    if (!measure_run(&r)) return;
#if defined(__APPLE__)
    if (r.host.empty()) return status_.notify("RAPL's energy counters are read by Linux's perf: a Mac's are powermetrics', as root", 1);
#endif
    constexpr int kRuns = 5;
    // (With an input file, through a shell of each run's own: it would be at its end after the first.)
    const std::string cmd = r.reads ? rapl_script("/bin/sh -c " + sh_word("exec " + sh_word(r.there) + " " + r.args), {}, kRuns) : rapl_script(sh_word(r.there), r.args, kRuns);
    const std::string last = cache_dir() + "/energy/" + std::to_string(std::hash<std::string>{}(r.program)) + ".json";
    const std::string doing = "Measuring " + r.name + "'s energy (" + std::to_string(kRuns) + " runs, then idle as long)\xE2\x80\xA6";
    const auto kept = std::make_shared<MeasureKept>(MeasureKept{.maker = "energy", .name = "energy"});
    // (Its joules kept at the commit checked out as it starts, for "What changed"; another machine's are its own.)
    const std::string built = workspace_.build_root(), root = feed_root(built.empty() ? r.dir : built, workspace_.open_folder());
    const std::string whose = r.name + (r.host.empty() ? std::string() : " on " + hop_label(r.host));
    measure(doing, "measuring " + r.name + "'s energy", r, kept, [this, kept, cmd, dir = r.dir, name = r.name, last, doing, root, whose, host = r.host](std::stop_token stop) -> std::function<void()> {
        std::string out, before_text, err;
        const GitHead at = git_head_read(root);
        fs_run(dir, cmd, &out, 1'800'000, stop);
        if (stop.stop_requested()) return {};
        const RaplMeasure m = rapl_output(out);
        fs_read(last, &before_text, 1u << 20);
        const RaplRun before = rapl_perf_json(before_text);
        const std::string md = rapl_markdown(m, name, before, kRuns);
        if (rapl_why(m).empty()) {
            // (Kept for the next time: perf's own lines.)
            const size_t a = out.find("blit: run\n"), b = out.find("blit: idle\n");
            (void)fs_mkdirs(parent_of(last), &err);  // (what is made in it says if this failed)
            if (a != std::string::npos) (void)fs_write(last, out.substr(a + 10, b == std::string::npos ? std::string::npos : b - a - 10), &err);
            (void)feed_keep_metrics(root, at, rapl_metrics(m, whose));
        }
        std::string why = rapl_why(m);
        if (why.starts_with("perf is not installed")) why = not_installed("perf", host);
        if (why.empty()) kept->file = "energy.md", kept->text = kept->log = md;
        else kept->no(why);
        return [this, md, name, why, doing] {
            status_.unnotify(doing);
            panels_.open_page("Energy: " + name, md);
            if (!why.empty()) status_.notify("Energy: " + why, 1);
        };
    });
}

}  // namespace blit
