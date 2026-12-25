#pragma once
// A notebook's cells as the Debug tab debugs them: between it, which speaks
// the Debug Adapter Protocol of the document it shows (stacks.md, line 41),
// and the kernel the cells run in, which knows no document, only the code it
// was given, each cell's named by a file of the kernel's own. A kernel is
// spoken to as Jupyter's debug protocol has it: that protocol's messages
// passed on, and one more request, dumpCell, which says the file a cell's
// code is named by. blit's own helper answers it (kernel.cpp), and so does
// any Jupyter kernel that says it has a debugger.
//
// What goes by is changed in both directions: a document's breakpoints are
// sent for the cells they are in, the answers put together again; a stack's
// frames, and whatever else names a place, are said of the document, and
// what called the cell (the kernel's own frames) is left out. Text in, text
// out: the feature that joins the two ends is appcelldebug.cpp.
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "kernel.hpp"

namespace blit {

namespace json {
class Value;
}

// A cell its kernel runs or could: its code as the kernel is given it, and
// the line of the document (from 0) that begins at.
struct DebugCell {
    std::string code;
    u64 line = 0;
    bool debugged = false;  // (the one being run in the debugger)
    std::vector<u32> lines = {};  // of code put together from several places (a note's blocks): the document's line of each of its own, from 0 (none: they follow `line`)

    // The document's line of one of the code's, both from 1.
    u64 line_of(i64 there) const;
};

// The line of a cell's code (from 0) that a run of it stops at first: the
// first that is no blank, comment or magic. 0 when there is none.
u64 cell_first_line(std::string_view code);

class CellDap {
public:
    // What is to be sent now: to the kernel, and to the Debug tab, each a
    // message's JSON.
    struct Out {
        std::vector<std::string> kernel, tab;
    };
    // `path`: the document. `cells`: those of the kernel, as the document
    // has them now. `debugpy`: a folder that has debugpy, for a Python that
    // has none of its own ("": none).
    CellDap(std::string path, std::string debugpy, std::function<std::vector<DebugCell>()> cells) : path_(std::move(path)), debugpy_(std::move(debugpy)), cells_(std::move(cells)) {}
    CellDap(const CellDap&) = delete;
    CellDap& operator=(const CellDap&) = delete;

    void asked(const json::Value& request, Out* out);  // the Debug tab's request
    void said(const json::Value& message, Out* out);   // the kernel's answer or event
    // The breakpoints are set and the kernel has the debugger: the cell can run.
    bool ready() const { return configured_ && attached_; }
    // The cell has run (or its kernel has gone): the session's end, for the tab.
    std::string over() const { return R"({"type":"event","seq":0,"event":"terminated","body":{}})"; }

private:
    // A document's breakpoints on their way, as the tab asked for them.
    struct Setting {
        i64 seq = 0;
        std::vector<std::string> answers;  // one each, in turn, as the tab is to have them
        std::set<size_t> taken;            // those the kernel has set in some file
        size_t to_come = 0;                // the files not answered for yet
    };
    struct Asked {
        size_t at = 0;  // its place in the answers
        i64 line = 0, there = 0;  // the document's, and the file's (from 1)
        DebugCell cell = {};      // the one it is in
    };
    struct Part {  // one file's
        std::shared_ptr<Setting> of;  // (null: blit's own, answered to no one)
        std::vector<Asked> asked;
    };
    struct Place {
        u64 line = 0;   // of the document, from 1
        bool ours = false;
    };
    std::vector<DebugCell> look();  // the cells now, their places noted
    void name(const std::vector<DebugCell>& cells, Out* out);  // the files of those not known asked for
    void set(const json::Value& request, Out* out);
    void set_held(Out* out);
    void stop_at_first(Out* out);
    void send_set(std::shared_ptr<Setting> of, const std::string& file, std::string_view breakpoints, std::vector<Asked> asked, Out* out);
    void answer(const Setting& of, Out* out) const;
    void take_set(const Part& part, const json::Value& message, Out* out);
    std::string file_of(const std::string& code) const;
    // Where a line of the document (from 1) is in the cells' files: the cell
    // being debugged first. Several places for a block that several include.
    struct There {
        std::string file;
        i64 line = 0;
        const DebugCell* cell = nullptr;
    };
    std::vector<There> at_line(const std::vector<DebugCell>& cells, i64 line) const;
    Place place(std::string_view file, i64 line) const;
    void rewrite(std::string& out, const json::Value& v) const;
    std::string retold(std::string_view text) const;

    std::string path_, debugpy_;
    std::function<std::vector<DebugCell>()> cells_;
    std::map<std::string, std::string> files_;  // by a cell's code ("": asked for)
    std::map<std::string, DebugCell, std::less<>> lines_;  // the cell each file is of (where its lines are in the document), as last seen
    std::map<i64, std::string> naming_;         // dumpCell's, on their way: the code
    std::map<i64, Part> parts_;                 // setBreakpoints', on their way
    std::map<i64, std::string> targets_;        // gotoTargets', the file each is of
    std::map<std::string, std::string> set_in_;  // the document's breakpoints, by file, as JSON
    std::vector<std::string> held_;             // requests that wait for a file's name, as JSON
    i64 seq_ = i64{1} << 30;                    // (blit's own requests', past the tab's)
    bool configured_ = false, attached_ = false;
    std::string first_file_;                    // stopped at its first line, there being no breakpoint: that cell's file until it has
    i64 first_line_ = 0;
};

// A cell that its notebook or note gives to be debugged, its turn in its
// kernel having come: what is done with it, each safe to call when the
// document or its kernel has gone meanwhile.
struct CellToDebug {
    std::string path, name;   // the document; the cell, as the Debug tab names it
    std::string python_dir;   // the folder whose Python its kernel runs in ("": a Jupyter kernel, which has a debugger of its own or none)
    u64 cell = 0;             // the kernel's name for it
    std::function<std::vector<DebugCell>()> cells;  // those of its kernel, as the document has them now
    std::function<void(std::string_view message)> tell;  // Kernel::dap
    std::function<void()> run, drop;  // it runs, stopped by the debugger; or is not to run after all
    std::function<void()> stop;       // Ctrl+C in it
    std::function<void()> again;      // debugged from its start again, once it has ended
    std::function<bool(std::function<void(const Kernel::Event&)>)> listen;  // Kernel::listen (false: it has gone)
};

}  // namespace blit
