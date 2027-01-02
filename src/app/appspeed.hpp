#pragma once
// What holds a file's code back, marked at its lines (appspeed.cpp): the
// loops its compiler did not vectorize, or left a tail of (loopreport.hpp),
// and the fields of its structs that threads share a cache line on
// (cacheshare.hpp). A sign in the gutter and words after the line. A
// feature of its own, through the parts of AppCore it takes. The loops asked
// for are in the Problems tab too.
#include <array>
#include <map>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "bufferaccess.hpp"
#include "finder.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class ClangFeature;
class DebugInfo;
struct Doc;
struct FrameDesc;
struct LoopReporter;
struct SourceLoop;
struct SpeedStore;  // (the project's files as they were read, kept by the worker)

// What asking a file's own compiler about it takes, for this and for the
// data layout planner (appdatalayout.cpp).
inline constexpr u64 kCodeFileMost = 2u << 20;  // a file larger is not read for what its code does
struct CodeCommand {
    std::vector<std::string> words;  // its outputs left out; its defines with it
    std::string dir, source, db;     // (source: the file it compiles, for a header)
    std::string note;                // the compiler, where it is one of your own, and the options set for the file ("": neither)
};
CodeCommand code_command(ClangFeature& compile, Workspace& workspace, const std::string& path);
std::string code_object(const std::string& path);  // where to have its object written
std::shared_ptr<const DebugInfo> code_debug_info(const std::string& object, std::stop_token stop, std::string* why);  // what that says; the object is removed
std::string code_error(const std::string& said);   // the first error a compiler printed, else its last line
u32 code_line(int set, std::string_view machine);  // a cache line's bytes: as set, else this machine's for what runs on it, else 64
bool code_doc(const Doc* d);                       // a C or C++ file's own text in a tab, saved on this machine
struct CodeProject {                               // the project's files, to be read off the main thread
    std::string root;
    FinderOptions how;
    std::map<std::string, std::string> open;       // those being typed in, as they are
};
CodeProject code_project(BufferAccess& docs, Workspace& workspace);
std::set<std::string> code_files(const std::string& root, const std::string& front, const FinderOptions& how, std::stop_token stop);  // its C and C++ files; of a very large one, those of the file's folder

class SpeedFeature {
public:
    SpeedFeature(BufferAccess& docs, PanelHost& panels, FrameAccess& frame, Status& status, Workspace& workspace, TaskRunner& tasks, ClangFeature& compile);
    ~SpeedFeature();

    // The commands, each on or off for the file in front. While on, the file
    // is compiled again each time it is saved.
    void loops() { toggle(kLoops); }
    void sharing() { toggle(kSharing); }
    bool loops_on() { return shown(kLoops); }
    bool sharing_on() { return shown(kSharing); }

    // A build's own reports, read from its files (appcpp.cpp), by source file.
    void take_loops(std::map<std::string, std::vector<SourceLoop>> by, i64 made);

    // The fields that a run was seen to wait for (appcounters.cpp), what is
    // said of each by its file and line; those of the last run go.
    void take_contention(const std::map<std::string, std::map<u32, std::string>>& by, i64 made);
    bool contention_off();  // (false: there was none)

    // A cache line's bytes here: the setting's (perf.cache_line), else this machine's.
    u32 cache_line() const;

    void marks(FrameDesc& fd);
    u32 gutter(const Doc& d, u64 line) const;  // the sign to draw (0: none)
    u64 gen(const Doc& d) const;               // changes with a file's signs
    bool busy() const { return asking_ > 0; }
    std::string dump();                        // (the tests: each mark in the file in front)

private:
    enum Kind : u8 { kLoops, kSharing, kContended };
    struct Mark {
        u32 line = 0;      // from 1
        std::string text;
        bool warn = true;  // (else only said: nothing holds it back)
        u32 sign = 0;      // the gutter's
        u32 col = 0;       // from 1 (0: not said)
    };
    struct File {
        std::string path;
        u64 doc = 0;               // its tab (0: none now)
        u64 revision = 0;          // the text the marks are of
        i64 stamp = 0;             // the file on disk they are of
        bool again = false, asking = false;
        bool ours = false;         // by the command (else a build's reports)
        std::vector<Mark> marks;   // by their lines
        std::vector<std::string> command;  // the compiler's, its outputs left out
        std::string dir, source;   // where it runs; the file it compiles
        i64 database = 0;          // (compile_commands.json's change time, when that was read)
        std::string db, note;
        std::vector<std::string> options, builds;  // (the options set for the file and compiler.builds, when it was worked out)
    };
    using Key = std::pair<Kind, std::string>;

    void take(Kind k, std::map<std::string, std::vector<Mark>> by, i64 made);
    static std::vector<Mark> loop_marks(const std::vector<SourceLoop>& loops);
    void toggle(Kind k);
    bool shown(Kind k);
    File* of(const Key& key);
    void ask(File& f, Kind k);
    void versioned(const Key& key, const std::string& version);
    void run_loops(File& f, const LoopReporter& by);
    void run_sharing(File& f, const std::string& version);
    void took(const Key& key, std::vector<Mark> marks, const std::string& said);
    void failed(const Key& key, const std::string& why);
    void off(const Key& key);
    void list_loops();  // the slow loops of the files asked about, in the Problems tab as they are now
    void adopt();  // tabs opened and closed: whose files' marks they show

    BufferAccess& docs_;
    PanelHost& panels_;
    FrameAccess& frame_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    ClangFeature& compile_;

    std::map<Key, File> files_;
    struct Listed {
        std::string path, text;
        u32 line = 0, col = 0;
        u8 severity = 2;
        bool operator==(const Listed&) const = default;
    };
    std::vector<Listed> listed_;  // the loops there now
    u64 problems_ = 0;            // and their set
    std::map<std::string, std::string> versions_;  // (what a compiler said of itself, by its name and folder)
    std::shared_ptr<SpeedStore> store_;
    u64 gen_ = 0, tabs_ = 0;
    int asking_ = 0;

    struct Note {
        std::vector<u32> cells;
        u64 font = 0;
    };
    std::map<std::pair<std::string, bool>, Note> notes_;  // (each text's cells, kept from frame to frame)
    std::vector<std::vector<GridNote>> note_views_;
};

}  // namespace blit
