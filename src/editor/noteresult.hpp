#pragma once
// A live result in a note: a ```result block names a build, a test run, an
// FPGA design's timing, a plot of a data file or a stretch of a waveform,
// and the note shows the newest there is of it with the run it came from.
//
//     ```result                 ```result                     ```result
//     build: ~/lab/cpu          waves: ~/lab/cpu/tb.vcd       plot: ~/lab/load.csv
//     task: firmware            signal: tb.clk                x: time
//     run: 2026-12-23 14:05:10  signal: tb.count (unsigned)   y: temp
//     ```                       from: 100 ns                  ```
//                               to: 240 ns
//                               ```
//
// What is read of it is kept as JSON beside the notes (note_result_key), so
// that where the project is not, or has not that run, the note shows what it
// showed last. "run:" freezes it at one run, by when that ended (a file's:
// when it was written). Here: the block read and written, what is kept, the
// Markdown a result is shown as. Text in, text out: noteresultread.hpp reads
// the results themselves.
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct NoteResultAsk {
    enum Kind : u8 { kBuild, kTest, kTiming, kPlot, kWaves, kKinds };
    Kind kind = kBuild;
    std::string target;                // the project's folder, or the file: as it is written, "~" the home folder
    std::string task;                  // (a run's: its name; "" whichever ran last)
    std::string x;                     // (a plot's: the column along x, "row" the rows' places; "" the first, if it never goes back)
    std::vector<std::string> y;        // (those plotted; none: every other one with numbers)
    bool points = false;               // (points, not a line)
    std::vector<std::string> signals;  // (waves: "tb.count (unsigned)"; none: the first there are)
    std::string from, to;              // (and the time shown, as it is written; "" from the start, to the end)
    i64 run = 0;                       // frozen at the run that ended then (seconds since 1970); 0: the newest
};
// The word a block's first line begins with ("build").
const char* note_result_word(NoteResultAsk::Kind k);
// A block's own lines (without its fences). False, and why: what is wrong, with its line.
bool note_result_ask(std::string_view block, NoteResultAsk* out, std::string* why);
// The same written again, fences and all.
std::string note_result_block(const NoteResultAsk& a);
// "2026-12-23 14:05:10 -0500" (a day in this machine's zone, read back in any), and that read; 0: it is no time.
std::string note_result_time(i64 at);
i64 note_result_time_read(std::string_view s);
// The name what is kept of it has, with no ending: another for whatever is asked otherwise.
std::string note_result_key(const NoteResultAsk& a);

// The result block a line of a note is in (from 0), and the change that
// freezes it at a run (0: follows the newest again). None: there is no such
// block there, or nothing to change.
std::optional<std::string> note_result_at(std::string_view note, u32 line);
struct NoteResultEdit {
    u32 from = 0, to = 0;
    std::string text;
};
std::optional<NoteResultEdit> note_result_freeze(std::string_view note, u32 line, i64 run);

// A result, as it is kept.
struct NoteResult {
    std::string title;  // "Build firmware"
    char how = ' ';     // '+' it went well, '-' it did not, ' ' neither is said
    std::string said;   // "ok, 12.3 s"
    std::vector<std::pair<std::string, std::string>> facts;  // "flash", "11.8 KB"
    std::vector<std::string> list;                           // (the tests that failed)
    std::string picture;  // a diagram's source (noteresultdraw.cpp)
    std::string file;     // or a picture's file, kept beside it: its name
    i64 at = 0;           // when its run ended, or its file was written
    std::string commit, branch;
    std::string made_by;  // (a file's: the run that wrote it)
    std::string stamp;    // (a file's: its time and size, by which it is known to be the same)
};
std::string note_result_json(const NoteResult& r);
bool note_result_parse(const std::string& json, NoteResult* out);

// A result as a note shows it now.
struct NoteResultShown {
    enum How : u8 {
        kReading,  // (asked for, not here yet)
        kWrong,    // the block says no result (why)
        kNone,     // there is none, here or kept (why)
        kLive,     // the newest there is
        kSaved,    // what was kept: the project has none here, or an older one (why)
        kFrozen,   // the run it is frozen at
    } how = kReading;
    NoteResultAsk ask;
    NoteResult result;
    std::string why;
    std::string picture;  // the picture's file, its whole path ("": it has none)
    i64 newer = 0;        // (frozen: when the newest run there is ended, if that is another)
};
// As Markdown, for a frame (noteembed.hpp's embeds have the same). `line`:
// the block's in the note, for the link that freezes it (-1: with none).
std::string note_result_markdown(const NoteResultShown& s, i64 line);
// What such a link asks: "result:freeze:12:1766516710"; run 0: to follow the newest. False: it is no such link.
bool note_result_link(std::string_view url, u32* line, i64* run);

}  // namespace blit
