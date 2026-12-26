#pragma once
// What a MATLAB kept at its prompt says back (appmatlab.cpp's session, and
// the debug adapter's own MATLAB, matlabdap.cpp): blit writes a line to its
// input for each thing it asks, and blit_session (the helper blit writes
// beside blit_figures) frames what blit asked for with marks on lines of
// their own, each starting with the byte 1:
//
//   \1B ID            the request ID has started
//   \1X ID            the lines after it, to the next mark, are its error's report
//   \1P ID LINE NAME|FILE  before X: a place of the error's stack, the innermost first
//   \1F ID PATH       a figure it drew (or changed), as a picture at PATH
//   \1L ID PATH       the same while it still runs (a drawnow or pause of its loop)
//   \1E ID STATUS     it has ended: 0 ran, 1 an error, 130 interrupted
//
// What comes between B and E is what the request printed; anything else is
// MATLAB's own (its banner, a debugger's line after dbstep). MATLAB's
// prompt, ">> ", or "K>> " when it has stopped in its debugger, is written
// with no newline after it, as the last thing before it reads its next
// line: seen at the end of what has come, it says where MATLAB is.
//
// Nothing here knows about windows or processes: bytes in, events out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A place an error came through, as the error itself has it: the function
// (or, for a file that cannot be read, its name), its file, the line.
struct MatlabPlace {
    std::string name, file;
    u32 line = 0;
};

struct MatlabSaid {
    enum Kind : u8 { kText, kBegin, kError, kFigure, kLive, kEnd, kPrompt } kind = kText;
    std::string id;     // kBegin, kError, kFigure, kLive, kEnd: the request's; kText: the request it is of ("" between requests)
    std::string text;   // kText: what was printed (lines, with their newlines); kError: the report; kFigure and kLive: the picture's path
    int status = 0;     // kEnd: 0 ran, 1 an error, 130 interrupted
    bool stopped = false;  // kPrompt: K>> (in the debugger), else >>
    std::vector<MatlabPlace> places = {};  // kError: where
};

class MatlabStream {
public:
    // `octave`: Octave's, whose debugger's prompt is "debug> ".
    explicit MatlabStream(bool octave = false) : octave_(octave) {}
    // What MATLAB wrote, as it came; the events it makes, appended to `out`.
    void feed(std::string_view bytes, std::vector<MatlabSaid>* out);
    // The request being answered ("" none).
    const std::string& current() const { return id_; }

private:
    void line(std::string_view l, std::vector<MatlabSaid>* out);
    void prompted(const std::vector<MatlabSaid>& prompts, std::vector<MatlabSaid>* out);
    bool octave_ = false;
    std::string part_;   // a line not ended yet
    std::string held_;   // the start of a line a mark came in the middle of
    std::string id_;     // between B and E
    bool error_ = false;  // after X
    std::string report_;
    std::vector<MatlabPlace> places_;  // (the next error's)
};

// Where each line of an error's report goes ("FILE:LINE", "" nowhere): the
// lines that name a place ("Error in solve (line 4)", "Error using ...",
// "Error: File: solve.m Line: 4 Column: 2", Octave's "    solve at line 4
// column 2"), each with the place of the stack it is.
std::vector<std::string> matlab_report_links(std::string_view report, const std::vector<MatlabPlace>& places);

// A MATLAB string literal: 'text', a ' doubled.
std::string matlab_quote(std::string_view s);

// The line written to a MATLAB at its prompt to run the code in
// FOLDER/ID.m where the prompt is (the base workspace, or the frame the
// debugger is in), framed: under try, so that an error is its report
// (unless `stop_on_error`: then MATLAB's own debugger stops at it).
std::string matlab_eval_line(std::string_view id, bool stop_on_error);
// A script's section as it is sent: with the script's own functions, which
// come after all of its code, as comments of blit's at the lines they are
// at in the script. Octave makes them before it runs the section
// (octavesession.cpp), MATLAB passes over them.
std::string matlab_section(std::string_view code, std::string_view script);
// A note's cell as it is sent: its functions and those the cells before it
// made (the last of each name) after its code, as matlab_section has a
// script's, each after a line "%blit-function %% NAME". MATLAB's session
// writes each into a file of its own, since its eval takes none.
std::string matlab_cell(std::string_view code, const std::vector<std::string>& before);
// The line for one of blit_session's own questions: blit_session('ask', ID, WHAT, ARGS...).
std::string matlab_ask_line(std::string_view id, std::string_view what, const std::vector<std::string>& args = {});

// A debugger's command, said at K>>, that MATLAB must be given at its
// prompt as it is (not inside blit's eval): dbstep, dbcont, dbquit, dbup,
// dbdown and their words after them.
bool matlab_debug_command(std::string_view line);

// A failed verifyEqual's (or assertEqual's) diagnostic, as matlab.unittest
// prints it, read into its expected and actual values and what differs:
// "Actual Value:" and "Expected Value:" blocks (each a value as MATLAB
// displays it), and for numbers the elements that differ, with the
// difference and the tolerance's words. False: not one of those.
struct MatlabDiff {
    std::string actual, expected;     // as printed, the lines under each heading
    std::vector<std::string> rows;    // "index  actual  expected  difference" a line each, for numbers that differ
    std::string tolerance;            // "Absolute tolerance: 1e-06" and the like, if it said
};
bool matlab_test_diff(std::string_view diagnostic, MatlabDiff* out);

}  // namespace blit

namespace blit {

// blit_session.m: the helper a MATLAB blit keeps at its prompt runs (written
// to blit's cache beside blit_figures, on MATLABPATH): what it does with
// each line blit writes, and the marks it frames the answers with.
std::string_view matlab_session_helper();
// Its functions that write a figure's picture, picture(f, PNG, w, h, scale,
// ppi), and say what it is called, figure_title(f), for another file of
// MATLAB's to end with (blit_figures, a run's).
std::string_view matlab_picture_function();

// blit --matlab-dap: MATLAB's debugger as a debug adapter on the standard
// input and output (matlabdap.cpp), for the Debug tab.
int matlab_dap_main();

}  // namespace blit
