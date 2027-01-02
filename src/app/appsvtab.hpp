#pragma once
// What appsv.cpp's tabs are made of, for the files SvFeature is in
// (appsv.cpp, appsvmatrix.cpp: the assertions across seeds, and
// appsvcov.cpp: coverage): a tab's
// kind, its text as it is made, what each of its lines is, and the
// feature's own state.
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "appsv.hpp"
#include "engine.hpp"
#include "filelist.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "svconfig.hpp"
#include "svcov.hpp"
#include "svlog.hpp"
#include "svmatrix.hpp"
#include "svreg.hpp"
#include "svregress.hpp"
#include "svuvm.hpp"

namespace blit {

enum SvKind : u8 { kSvRegress, kSvLog, kSvAsserts, kSvClasses, kSvFactory, kSvConfigDb, kSvRand, kSvRegs, kSvCov, kSvCross, kSvXTrace, kSvCompare, kSvConflicts, kSvWhy, kSvFlow, kSvPipe, kSvExplain, kSvMatrix };

// The tab's styles: 3 the accent and 4 quieter (view_fill's), and these.
inline constexpr u8 kStPlain = 0, kStAccent = 3, kStMuted = 4, kStError = 5, kStWarn = 6, kStOk = 7;

inline std::string leaf(const std::string& p) { return std::string(path_base(p)); }

inline std::string folder(const std::string& p) {
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? std::string(".") : p.substr(0, s);
}

inline std::string pad(std::string s, size_t n) {
    if (s.size() < n) s.resize(n, ' ');
    return s;
}

inline std::string shq(std::string_view w) { return sh_word(w); }

// The folder a job leaves its results in, beside its log.
inline std::string job_folder(const RegressJob& j) { return j.log.ends_with(".log") ? j.log.substr(0, j.log.size() - 4) : j.log + ".d"; }

// What a line of a tab is: a place in a source, a job, a time, a coverpoint.
struct SvAct {
    std::string file;
    u32 line = 0;
    i64 job = -1;
    std::string time;
    i64 group = -1, point = -1;
    i64 bin = -1, run = -1;  // (coverage's) a bin of that point; a run's line
    std::string path;  // (a why's line) the signal to ask why of next
    i64 at = -1;       // and at what time
};

inline constexpr size_t kSvLogLines = 1'000'000;  // of a log, the most read into its tab

struct SvTab {
    u8 kind = 0;
    // A why's: the signal and time shown, and those shown before it (b goes back).
    std::string why_path;
    i64 why_at = -1;
    std::vector<std::pair<std::string, i64>> trail;
    // A pipeline's: each cycle's time, the column its cells start at (two a cycle), and its Kanata log.
    std::vector<u64> col_times;
    u32 col0 = 0;
    std::string kanata, kanata_path;
    std::vector<SvAct> acts;  // (each line's, from the first)
    // A log's: its lines, each read, and what is shown of them.
    std::string path;
    std::vector<std::string> lines;
    std::vector<LogLine> parsed;
    bool cut = false;  // the log is longer than what is read of it
    LogSev least = LogSev::kNone;
    std::string component, id;
    // A regression's: the run shown (the one going on, or one kept).
    bool live = false;
    RegressRun run;
    std::string kept;  // (a kept run's file)
    bool failed_only = false;
    // A class's constraints, and its preview.
    SvRandClass rc;
    std::vector<std::vector<std::string>> samples;
    u32 sample_fails = 0;
    std::vector<SvConflict> conflicts;
    std::vector<std::string> bounds;
    std::string note;
    // A register map's.
    RegMap map;
    // A cross's: which.
    size_t group = 0, point = 0;
};

// A tab's text as it is made: runs of styles, and each line's act.
struct SvOut {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<SvAct> acts;
    void put(std::string_view s, u8 st = kStPlain) {
        if (s.empty()) return;
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    }
    void end(SvAct a = {}) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(kStPlain);
        text += '\n';
        acts.push_back(std::move(a));
    }
};

// What a log says a run came to, all of the file read: a worker's call, which
// ends early once `stopped` says so.
inline LogVerdict judge_log(const std::string& path, int status, const std::function<bool()>& stopped) {
    if (!is_remote(path)) return regress_judge_file(path, status, stopped);
    std::string text;
    fs_read(path, &text, 64u << 20);
    return regress_judge(text, status);
}

struct SvFeature::SvUi {
    // The configurations, as last read (.blit/sim.json), and why they could not be.
    std::string cfg_path, cfg_why;
    i64 cfg_stamp = -1;
    u64 cfg_choice = 0;  // (chosen_changes() as it was read)
    SimConfigs cfgs;
    // The active configuration's lists put together, written flat for the servers.
    std::string fl_key, flat;
    std::vector<std::pair<std::string, i64>> fl_stamps;
    std::shared_ptr<const FileList> fl;
    // "Run the simulation…": its terminal and its log.
    u64 run_term = 0;
    std::string run_log, run_name;
    std::string run_dir, run_waves;  // (the run's folder; the dump blit's run line writes there, its name, if it writes one: opened as the run ends)
    i64 run_started = 0;
    std::function<void()> run_again;  // (this run, once more: rerun on save's)
    // The dump a run about to start writes (Questa's and xsim's, by blit's
    // run line: sim_waves_file), kept to be opened as it ends.
    void waves_for(const SimConfig& c, const std::string& dir) {
        const std::string w = sim_waves_file(c, dir);
        run_dir = dir;
        run_waves = w.empty() ? std::string() : leaf(w);
        run_started = static_cast<i64>(std::time(nullptr));
    }
    // The regression going on (or the last).
    struct Regress {
        RegressRun run;
        std::string root, dir, json, submit;
        u32 workers = 1, timeout = 0;
        SimConfigs cfgs;
        std::map<std::string, std::string> flats;      // (each configuration's flat list)
        std::map<std::string, int> compile;            // (each configuration's compile: -1 going, 0 done, 1 failed)
        std::map<std::string, std::string> compile_error;
        std::vector<std::string> to_prepare;           // configurations whose step before the compile has not run yet
        std::map<std::string, std::string> prepared;   // (each such step run: why it failed, "" it did not)
        std::set<std::string> unprepared;              // (those not compiled for that)
        std::vector<std::shared_ptr<Engine>> compilers;
        std::map<size_t, std::shared_ptr<Engine>> engines;  // (each job going, by its index)
        std::map<size_t, u64> began;
        size_t next = 0;
        bool compiled = false, done = false, stopped = false;
        u64 started_ns = 0;
        std::shared_ptr<struct RunUnderWay> kept;  // (for Recent runs: finishedruns.hpp)
    };
    std::shared_ptr<Regress> reg;
    u64 regress_doc = 0;
    u64 kept_doc = 0;  // (a kept run's tab, beside it)
    // A job run again: being made ready (its sources given their covers),
    // what it leaves beside its log, and the grid's column it is of.
    std::shared_ptr<Engine> again;
    bool again_waits = false;
    std::string run_job;
    // The assertions across seeds (appsvmatrix.cpp): a run's jobs, what the
    // results of each say, and the grid they make.
    struct Checks {
        RegressRun run;
        std::string from;              // the run's record, or the folder of results, which says which this is
        std::weak_ptr<Regress> live;   // the regression going on it is of
        bool results = false;          // a folder of results blit did not write: no configuration of theirs
        std::vector<std::shared_ptr<const CheckResults>> jobs;  // (null: none, or not read yet)
        std::vector<u8> asked;         // each job: its results read, or to be
        std::set<size_t> again;        // those that are now what a run again came to
        struct Pending {
            size_t job = 0;
            std::string log, dir;
            int status = 0;
            bool again = false;
        };
        std::vector<Pending> pending;
        bool reading = false;
        CheckMatrix grid;
        // How it is shown, and where: each column's job and where it starts.
        bool flagged_only = false;
        u8 cells = 0;  // 0 as they fit, 1 with the counts, 2 the marks alone
        std::vector<size_t> cols;
        std::vector<u32> starts;
        u32 end = 0;
        u64 said_at = 0;  // the line left empty for what the cell at the cursor is
    };
    std::shared_ptr<Checks> checks;
    bool checks_last = false;  // (a folder of results opened after the last regression started: what is shown again)
    std::weak_ptr<Checks> run_grid;
    i64 run_cell = -1;
    std::string matrix_note;
    u64 matrix_note_font = 0;
    std::vector<u32> matrix_note_cells;
    std::vector<GridNote> matrix_view_notes[kMaxViews];
    // The assertions last read, and from what.
    std::vector<AssertRow> asserts;
    std::string asserts_from;
    // Functional coverage as last loaded (appsvcov.cpp): what is shown, all
    // of its runs' or `cov_run`'s alone; and each coverpoint's place in the sources.
    FuncCov cov, cov_all;
    i64 cov_run = -1;
    std::string cov_lines;                            // what is said of the lines that ran
    std::vector<std::pair<std::string, bool>> cov_said;  // what was not read (true), or the database does not say
    std::shared_ptr<CovLoad> cov_load;                // (being read)
    bool cov_looking = false;                         // (a regression's coverage looked for)
    std::string cov_from;
    std::map<std::string, std::map<std::string, HdlPlace>> cov_places;  // (group's short name, point)
    struct Notes {
        u64 key[4] = {};
        std::vector<std::pair<u64, std::vector<u32>>> lines;
        std::vector<std::string> texts;
    };
    std::map<u64, Notes> notes;
    std::vector<GridNote> view_notes[kMaxViews];
    u64 cov_gen = 1;
    // A constraint preview's run, and whether what it printed is still to be
    // taken in (its engine has ended a moment before that happens here).
    u64 rand_made = 0;  // (previews begun: the last one's number)
    std::shared_ptr<Engine> rand_engine;
    bool rand_pending = false;
    u64 tab_ids[24] = {};
};

}  // namespace blit
