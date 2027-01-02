#pragma once
// What a build says is wrong, read from its output as it comes: GCC's and
// Clang's "path:line:col: error: message" (and warning, fatal error),
// CMake's "CMake Error at path:line (command):" with the lines under it,
// make's "path:line: *** message", Python's tracebacks (the innermost
// frame of the program's own, and the exception), its warnings and
// pytest's "path.py:line: AssertionError"; MATLAB's errors and warnings
// (buildmatlab.cpp); and the sanitizers' reports
// (AddressSanitizer, LeakSanitizer, ThreadSanitizer, MemorySanitizer: at
// the first frame of a stack in the program's own files, what was wrong;
// UndefinedBehaviorSanitizer's "path:line:col: runtime error: ..."). A
// compiler's notes, the include chain and instantiation context before its
// problem, and a sanitizer's stacks are the problem's notes. The bytes are a terminal's: the
// escape sequences are dropped, and a line a carriage return goes back
// over (Ninja's progress) is the line written over it (an engine's
// progress is read from it before, and from the line still being written).
//
// Relative paths are the folder the build runs in, or one make or Ninja
// says it entered ("Entering directory"): the one the file is in. It runs
// on the thread that reads the build's output (appterm.cpp); nothing here
// knows about windows.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common.hpp"
#include "escapes.hpp"

namespace blit {

struct BuildMatcher;  // (buildmatch.hpp)
struct BuildMatchers;

// A place a problem goes on to name: a compiler's "note:", a header in an
// include chain, a frame of a sanitizer's stack, the other access of a race.
struct BuildNote {
    std::string path;  // as BuildProblem's (empty: a line of text with no place)
    u32 line = 0, col = 0;
    std::string message;
};

// A fix the compiler wrote for a problem (Clang's and GCC's
// -fdiagnostics-parseable-fixits: `fix-it:"path":{3:5-3:9}:"text"`): the
// bytes from line l0 column c0 to line l1 column c1 (all from 1, the end
// not taken) made `text`.
struct BuildFix {
    std::string path;
    u32 l0 = 0, c0 = 0, l1 = 0, c1 = 0;
    std::string text;
};

// A failed test's problem: what it says, then whose it is, so that a long
// name does not push the why off the line ("assert 1 == 2 (test_first)").
std::string test_problem(std::string_view message, std::string_view name);

struct BuildProblem {
    std::string path;   // the file: a full path, where one could be made
    u32 line = 1;       // from 1
    u32 col = 0;        // from 1; 0: not said
    u8 severity = 1;    // 1 an error, 2 a warning (the language server's numbers)
    std::string message;
    std::string code;   // the tool's own name for it, where it gives one (a lint rule, a VUID); "" if none
    std::vector<BuildNote> notes;  // what it goes on to name, in order
    u32 count = 1;      // the times the output said it (a validation message, every frame: one row); more than 1 from the scan: that many so far, for the row already found
    u32 group = 0, seq = 0;  // (the editor's: its file, by the order the files came in, and its own place in that order)
    std::vector<BuildFix> fixes;   // the compiler's fixes for it (and for its notes), to make with a key
    u64 out_line = 0;              // the output's line it was said on (from 1; 0: not known)
    u64 heat = 0;                  // (an optimisation remark's: how much a profile has at its place; 0: nothing, or no profile)
};

inline constexpr std::string_view kStressResult = "blit-stress";  // (a TestResult's framework)

class BuildScan {
public:
    // dir: the folder the build runs in, a path here or "ssh://host/path"
    // there. exists: whether a file is there, for a relative path that
    // could be from more than one folder (none: the latest folder entered).
    // by_name: the full path of the one file of the project with a name, for
    // a bare name that is in none of those folders (ASan's on macOS,
    // symbolised by atos: "ring.cpp:16"), or "*.ext" for the one file with
    // that extension; empty when it is not one file's.
    explicit BuildScan(std::string dir, std::function<bool(const std::string&)> exists = {}, std::function<std::string(const std::string&)> by_name = {});

    void feed(std::string_view bytes);
    // An engine that draws its bars in place on a terminal, moving the
    // cursor up and over them and letting a row wrap into the next
    // (probe-rs 0.32.0's three, Erasing, Programming and Verifying, as
    // indicatif draws them): its progress read from the rows the terminal
    // shows, after each piece fed (screen), not from its bytes as lines.
    bool wants_screen() const;
    void screen(const std::vector<std::string>& rows);
    // The end: the last line, and what waited on lines after it. Not `ended`:
    // a followed output gone quiet, which may go on (a timing not met is
    // said of it only once it is the run's last word: the figures after
    // placement are not).
    void finish(bool ended = true);
    // init.lua's patterns the output is read with (blit.build.matcher), given
    // before the first bytes; none: none of them.
    void use_matchers(std::shared_ptr<const BuildMatchers> m);
    // Given instead of `exists` where asking is slow (another machine: a round
    // trip each): whether a file is there, asked only for the names in
    // MATLAB's errors, which say no folder and may be MATLAB's own functions,
    // and once for each. (With neither, such a name is no place.)
    void look_with(std::function<bool(const std::string&)> there);

    // What was found since this was last emptied (the caller takes them).
    std::vector<BuildProblem>& found() { return found_; }
    // The folders entered, as full paths, the latest last; and a count that
    // goes up when they change.
    const std::vector<std::string>& dirs() const { return seen_; }
    u64 dirs_gen() const { return dirs_gen_; }
    u64 lines() const { return lines_; }
    // What the run came to, in a few words, for its task's row: the tests'
    // count ("12 passed, 1 failed"), a firmware's size ("text 14.2 KB"),
    // timing's worst slack; "" when its output said none of that.
    const std::string& summary() const { return summary_; }

    static constexpr size_t kMaxProblems = 5000;  // a run's, at most
    static constexpr size_t kMaxLine = 4096;      // bytes of a line looked at
    static constexpr size_t kMaxNotes = 100;      // a problem's, at most (a deep stack's frames)

private:
    void line(std::string_view text);
    void cr_redraw();
    // Each kind of output in a file of its own, taking a line if it is one
    // of its kind (true), and told when the output has ended (what a kind
    // was holding for the lines after it, it adds then):
    bool validation_line(std::string_view text);  // buildvalidation.cpp: Vulkan's and Metal's validation messages
    void validation_end();
    void add_counted(BuildProblem m, std::string key);  // (one said again: its row counted)
    bool gpu_line(std::string_view text);         // buildgpu.cpp: compute-sanitizer's reports
    void gpu_end();
    bool matcher_line(std::string_view text);     // buildmatch.cpp: init.lua's patterns (blit.build.matcher)
    void matcher_end();
    bool tool_line(std::string_view text);        // buildtools.cpp: linkers, assemblers, HDL tools, shader compilers, Python's tools
    void tool_end();
    bool test_line(std::string_view text);        // buildtests.cpp: test frameworks' results, sizes, timing
    void test_end(bool ended);
    bool rust_line(std::string_view text);        // buildrust.cpp: Rust's test programs, a panic's place
    void rust_panic_end();
    bool go_line(std::string_view text);          // buildgo.cpp: go test's results, a panic's place
    void go_end(std::string_view package, bool failed);
    std::string go_file(std::string_view package, const std::string& file);
    struct GoTest;
    GoTest& go_test(std::string_view name);
    bool hdlgen_line(std::string_view text);      // buildhdlgen.cpp: Veryl's errors and tests, SpinalHDL's, sbt's and mill's
    void hdlgen_flush();
    void hdlgen_end();
    bool suite_line(std::string_view text);       // buildsuites.cpp: compilers' test suites, lit's and DejaGnu's results
    void rust_result(std::string_view name, u8 result, std::string_view message, std::string_view path = {}, u32 line = 0, double seconds = 0);
    bool cmake_line(std::string_view text);
    bool python_line(std::string_view text);
    bool matlab_line(std::string_view text);      // buildmatlab.cpp: MATLAB's errors and warnings
    void matlab_end();
    bool octave_line(std::string_view text);      // (and Octave's)
    void octave_end();
    void matlab_using();
    bool matlab_file();
    std::string matlab_place(std::string_view name);  // (a name in its stack: the project's file, "" if none)
    bool compiler_line(std::string_view text);
    bool tex_line(std::string_view text);  // LaTeX's -file-line-error lines, Typst's errors and warnings
    bool report_line(std::string_view text);
    bool sanitizer_line(std::string_view text);
    void sanitizer_end();
    void entered(std::string_view text);
    void wrapped_join();
    void wrapped_stop();
    void wrapped_end();
    void cmake_end();
    // A problem found (none if it was found before, or there are too many):
    // the one added, to put its code and notes on, until the next is added.
    BuildProblem* add(std::string_view path, u32 line, u32 col, u8 severity, std::string_view message);
    std::string resolve(std::string_view path);

    std::string prefix_;  // "ssh://host" for a folder there; empty here
    std::string base_;    // the folder the build runs in (a path, after the prefix)
    bool windows_ = false;  // that folder is a Windows machine's: "C:\\a\\b.cpp" is a path (windowshost.hpp)
    std::function<bool(const std::string&)> exists_;
    std::function<bool(const std::string&)> look_;  // (look_with's, what it said kept in looked_)
    std::unordered_map<std::string, bool> looked_;
    std::function<std::string(const std::string&)> by_name_;
    std::vector<std::string> dirs_;  // entered and not yet left
    std::vector<std::string> seen_;  // every folder entered, with the prefix
    std::vector<std::string> hints_; // folders "make -C" was told to go into
    u64 dirs_gen_ = 0;
    std::unordered_map<std::string, std::string> resolved_;  // (for the folders as they are now)

    // The bytes: a line being put together, and where in an escape sequence
    // they are. Of an OSC sequence (ESC ] ... BEL) the text is kept: blit's
    // own, from its pytest plugin, a test's result as it comes (osc()); the
    // others, nothing.
    EscapeScan esc_{8192};
    std::unordered_set<std::string> tested_;  // (the places it said tests failed at: pytest's own line for one after, "file:9: AssertionError", is the same failure)
    bool telling_ = false;
    void osc(std::string_view text);
    bool cr_ = false;  // a carriage return: what comes next is written over the line
    std::string line_;
    u64 lines_ = 0;

    // A compiler's problem, held for its notes (and the source lines and
    // carets under it and them); and for a line after it or a note: Clang
    // writing to a terminal wraps its message to the terminal's width, onto
    // lines under it (wrap_note_: the last note's).
    bool held_ = false, wrap_ = false, wrap_note_ = false;
    BuildProblem wrap_problem_;  // (its path as written; its notes' made full)
    // What comes before a compiler's problem or note: an include chain,
    // GCC's instantiation context; and the line it last went on at (it is
    // the next problem's or note's only from the line after).
    std::vector<BuildNote> chain_;
    u64 chain_at_ = 0;
    // The last line six spaces in under it: its message, unless carets come
    // next (then it was the source line, printed with no line number).
    bool wrap_held_ = false;
    std::string wrap_line_;
    // CMake's problem, whose message is the lines under it; one outside the
    // project (in a module of CMake's), held for its call stack's frames.
    bool cmake_ = false;
    u8 typst_sev_ = 0;  // (Typst's "error: ..." just read: its place is on a line under it)
    std::string typst_message_;
    u64 typst_line_ = 0;
    bool cmake_outside_ = false, cmake_held_ = false, cmake_stack_ = false, cmake_value_ = false;
    BuildProblem cmake_problem_;
    // A sanitizer's report: what it says is wrong (and what was read or
    // written, or leaked); its stacks' frames and their headings, as notes;
    // and the first frame in the program's own files, once one has come.
    bool san_ = false, san_taken_ = false;
    std::string san_kind_, san_what_;
    BuildProblem san_problem_;  // (its path as written)
    // Python's traceback: its innermost frame of a file's own, so far.
    bool py_ = false;
    std::string py_path_;
    bool py_library_ = false;  // (py_path_ is a library's)
    u32 py_line_ = 0;

    // buildmatlab.cpp: an error being read (1 its message after "Error
    // using", 2 its stack, 3 a file's "Error: File:" message, 4 the rest of a
    // wrapped "Error: File:", gathered in mat_message_), whether it
    // has been placed, the line after a frame (its code), what it says,
    // the function "Error using" named, the line before (the message of
    // an error with no "Error using"); a warning whose stack may follow.
    u8 mat_ = 0;
    bool mat_placed_ = false, mat_source_ = false, mat_warned_ = false;
    std::string mat_message_, mat_using_, mat_prev_, mat_warning_;
    u32 mat_using_line_ = 0;
    // Octave's: 1 a message whose stack may come, 2 in its stack.
    u8 oct_ = 0;
    int oct_level_ = 1, oct_lines_ = 0;
    std::string oct_message_;
    BuildProblem mat_file_;

    // (Each kind's own state, below its name.)
    // buildgpu.cpp: compute-sanitizer is running; an error being read (0
    // none; else how good the place found so far is, 4 the best), whether
    // its message says what is wrong with the address yet.
    bool gpu_on_ = false, gpu_said_ = false;
    u8 gpu_ = 0;
    BuildProblem gpu_problem_;  // (its path as written)
    // buildsuites.cpp: DejaGnu's tool ("\t\t=== gcc tests ==="), the file its
    // last result was of and whether one of it failed; lit's count being read.
    std::string dejagnu_tool_, dejagnu_file_;
    bool dejagnu_failed_ = false, lit_counts_ = false;
    // buildrust.cpp:
    // The test program running, the test whose output the lines are, and a
    // panic being read: its place, its message so far.
    std::string rust_program_, rust_test_, rust_path_, rust_message_;
    u32 rust_line_ = 0, rust_col_ = 0, rust_lines_ = 0;
    bool rust_panic_ = false;
    // buildgo.cpp:
    // A package's tests (and theirs) so far, each with the last lines it
    // logged; the one whose lines come now (-1: none), how far in the line
    // being read was (npos: none), whether a panic's trace goes on, an
    // example's text being read (1 got, 2 wanted).
    struct GoLog {
        std::string file;  // (as printed: its name alone; "" for none)
        u32 line = 0;
        std::string text;
        u64 out_line = 0;
    };
    struct GoTest {
        std::string name;
        u8 result = 0;  // (TestResult's)
        double seconds = 0;
        std::vector<GoLog> logs;
    };
    std::vector<GoTest> go_tests_;
    std::unordered_map<std::string, size_t> go_index_;  // (by name)
    int go_at_ = -1;
    size_t go_log_ = std::string::npos;
    bool go_trace_ = false;
    u8 go_example_ = 0;
    // buildhdlgen.cpp:
    // An error being read with the diagram under it (its path as written),
    // the source line the diagram is at; the name said of it before; a
    // place whose message is on the next line; and the last line that is no
    // stack's frame, and whether a frame of the design's own came after it.
    enum : u8 { kGenNone, kGenDiagram } gen_ = kGenNone;
    bool gen_framed_ = false;
    BuildProblem gen_problem_;
    BuildNote gen_place_;
    u8 gen_place_severity_ = 0;
    std::string gen_code_, gen_said_;
    u64 gen_code_at_ = 0, gen_place_at_ = 0;
    u32 gen_line_ = 0;
    // buildvalidation.cpp:
    // A validation message being read (its lines go on to its end), what it
    // is so far (its path as written; none: no place), whether it is one to
    // show (not the layer's Information), where in it the lines are; and
    // each message's first problem, with the times it has been said.
    u8 val_ = 0;
    bool val_show_ = false, val_said_ = false, val_spec_ = false, val_more_ = false;
    BuildProblem val_problem_;
    std::unordered_map<std::string, BuildProblem> val_seen_;
    // buildmatch.cpp:
    std::shared_ptr<const BuildMatchers> matchers_;
    const BuildMatcher* match_held_ = nullptr;  // the one whose problem the lines after its first are going on with
    BuildProblem match_problem_;
    u32 match_more_ = 0;
    // buildtools.cpp:
    bool tool_more(std::string_view text);
    void tool_flush();
    bool tool_ghdl(std::string_view path, u32 line, u32 col, std::string_view m);
    bool tool_ld(std::string_view body, bool prefixed);
    bool tool_upper(std::string_view rest, u8 severity);
    bool tool_place(std::string_view text);
    void tool_command(std::string_view text);
    // Vivado's simulator's, as it runs: "Error: message", over the line that says where.
    bool tool_xsim(std::string_view text);
    std::string tool_xsim_said_;
    u8 tool_xsim_sev_ = 0;
    u64 tool_xsim_at_ = 0;  // (the output's line it began on)
    void tool_script(std::string_view text);  // (vivado's command: the script it sources)
    std::string tool_ld_source(std::string_view where, u32* line);
    // A problem held for the lines under it (its path as written): what
    // they add to it depends on the tool's.
    enum : u8 { kHeldNone, kHeldVerilator, kHeldDiagram, kHeldPyright, kHeldNotes, kHeldSpirv, kHeldTsc, kHeldTscSource, kHeldMacUndefined, kHeldMacDuplicate, kHeldIcarus } tool_held_ = kHeldNone;
    BuildProblem tool_problem_;
    u32 tool_diagram_line_ = 0;  // (the source line a diagram is at)
    bool tool_vl_timed_ = false;  // (the problem held is a Verilator model's, said as it ran: its $stop folds into it)
    bool tool_problem_ld_ = false;  // (a linker's: counted in tool_ld_found_)
    // The last line that could head Ruff's or naga's diagram (its place is
    // on the line under it: " --> a.py:3:5", "┌─ s.wgsl:2:9"), and which.
    std::string tool_header_;
    u64 tool_header_at_ = 0;
    // ld's "in function `f':" for the line under it, and the problems ld's
    // lines gave since its exit status was last said.
    std::string tool_ld_fn_;
    u64 tool_ld_fn_at_ = 0;
    u32 tool_ld_found_ = 0;
    size_t tool_ld_last_ = 0;  // (count_ after ld's last problem was added: for a note under it)
    // Icarus's cascade of "syntax error" and "error: Invalid module item."
    // lines, folded into the problem its first made (held: kHeldIcarus): how
    // many, to which line, and a "sorry:" in it to lead with.
    static bool icarus_says(std::string_view m);
    void tool_icarus(std::string_view file, u32 line, std::string_view m);
    u32 tool_icarus_n_ = 0, tool_icarus_to_ = 0;
    u64 tool_icarus_at_ = 0;  // (the output's line it began on)
    std::string tool_icarus_sorry_, tool_icarus_hint_;
    // Whose bare "ERROR:" and "Warning:" lines these are (Yosys's or
    // nextpnr's), and the files their commands named, as make echoed them.
    enum : u8 { kRunNone, kRunYosys, kRunNextpnr, kRunXsim } tool_run_ = kRunNone;
    std::string tool_qsb_, tool_spv_, tool_pcf_, tool_metal_;
    // Vivado's: the script its command sources (-source build.tcl), and the
    // last of its commands it echoed ("# synth_design ..."), for a message
    // with no file of its own (Common 17-69: the command that failed).
    std::string tool_tcl_, tool_echo_;
    std::string sim_end_;  // (Outcome::sim_end, as read)
    bool tool_metal_looked_ = false;  // (the project's one .metal file, looked for once)
    // pre-commit's hook that failed: its name and id.
    bool tool_hook_ = false;
    std::string tool_hook_name_, tool_hook_id_;
    // buildprogress.cpp:
public:
    // How far an engine flashing a board or programming an FPGA has got
    // (OpenOCD, probe-rs, J-Link Commander, esptool, openFPGALoader,
    // picotool), read from the line it is redrawing as well as finished
    // ones; at the end, what it came to.
    struct Progress {
        std::string engine;              // whose ("esptool"); empty: no engine's output yet
        std::vector<std::string> done;   // the stages done, in order ("Erase")
        std::string stage;               // the one under way ("Program"); empty: none
        i32 percent = -1;                // of it; -1: not said
        std::string step;                // a build's step within it, where the tool names one ("Global Placement")
        u64 bytes = 0, total = 0;        // done, and in all, where the tool says (0: not said)
        bool failed = false;             // (its problem is among found())
        bool left = false;               // the board was told to run what was written, and went: the tool's exit code after is no failure
        std::string summary;             // once the output has ended: "Flashed 41.2 KB in 1.8 s, verified"
        std::string cut;                 // the stage under way when the output ended, and its percent: where
        i32 cut_percent = -1;            // a run then stopped, or ended with no word of the tool's, stopped
    };
    const Progress& progress() const { return progress_; }
    u64 progress_gen() const { return progress_gen_; }  // (counts up only as what is shown changes: the stage, its percent, a stage done)
    // The task's command, before the first bytes: whose output it is, where
    // it names an engine (probe-rs prints nothing but its error).
    void use_command(std::string_view command);
    // In words: "Program 62% 25.4/41.2 KB"; with stages, those done first: "Erase ✓ · Program 62% 25.4/41.2 KB".
    static std::string progress_words(const Progress& p, bool stages);

private:
    bool progress_line(std::string_view text, bool unfinished);  // (unfinished: the line being redrawn, read for its bar)
    void progress_engine(u8 engine);
    void progress_end();
    void progress_changed();
    Progress progress_;
    u64 progress_gen_ = 0, prog_key_ = 0;
    u8 engine_ = 0;
    bool line_new_ = false;  // (the line has changed since it was last looked at)
    bool screen_row_ = false;  // (a row of the terminal's being read: screen)
    bool prog_verified_ = false, prog_unchanged_ = false, prog_flash_ = false, prog_wrote_ = false;
    bool prog_verify_ = false;  // (its command asks for the flash to be verified)
    bool prog_build_ = false;  // (a build's stage has begun: Vivado's synth_design and the rest)
    int prog_steps_ = 0;       // (synthesis's steps begun)
    u64 prog_bytes_ = 0;  // written, as the tool says
    double prog_seconds_ = -1, prog_took_ = -1, prog_start_ = 0;  // the writing's time and the run's, as the tool says; when its first line came
    double made_ = 0;  // (when the run began: its time, where its lines all came at once)
    std::string prog_error_;  // an error said before the failure it explains
    // A failure whose words go on over the lines after it (picotool wraps
    // them at its width), and the notes after it (the devices it saw), all
    // held until the output ends.
    bool prog_holding_ = false;
    bool prog_caused_ = false;  // (what is held is an error and its causes: probe-rs's)
    std::string prog_held_;
    std::vector<std::string> prog_notes_;
    void progress_hold(std::string_view text);
    void progress_release();
    // buildtests.cpp:
public:
    // A test's result as the run's output gave it: GoogleTest's
    // "Suite.Name", Catch2's and doctest's test case, Unity's function,
    // CTest's test; by the numbers of TestCase::Result (tests.hpp).
    // Or how far "Run the test many times" is (stressrun.hpp's run.sh), as framework
    // kStressResult, its counts the name.
    struct TestResult {
        std::string name, framework;  // (framework: "GoogleTest", "Catch2", "doctest", "Unity", "CTest", "Rust", "Go")
        u8 result = 0;                // 1 passed, 2 failed, 3 skipped
        std::string message;          // a failure's, or why it was skipped
        std::string path;             // (pytest's, from blit's plugin: where it failed, and how long it took)
        u32 line = 0;
        double seconds = 0;
        std::string program = {};     // (Rust's: the test program it is in, cargo_program_name's or nextest's id; Go's: its package: names are a program's own)
        std::string dir = {};         // (the build folder CTest said it runs, where one did: "Test project DIR")
    };
    // A size the output gave: a memory region's, as the linker's
    // --print-memory-usage has it (total: the region's), or a section's from
    // size (text, data, bss; total 0).
    struct SizeUsed {
        std::string name;
        u64 used = 0, total = 0;
    };
    // What the run came to, as summary() says it: the tests' counts, the
    // sizes, timing's words.
    struct Outcome {
        bool tests = false;  // (a count was given)
        u32 passed = 0, failed = 0, skipped = 0;
        std::vector<SizeUsed> sizes;
        std::string timing;
        std::string sim_end;  // a simulation's end, as its simulator said it: "$finish at 100 ns", "$fatal at 40 ns"
        std::string gpu;      // compute-sanitizer's count: "5 GPU errors"
    };
    std::vector<TestResult>& test_results() { return results_; }  // (since last emptied: the caller takes them)
    const Outcome& outcome() const { return outcome_; }
    u64 outcome_gen() const { return outcome_gen_; }  // (counts up as it changes)
    // An outcome in words; with the sizes' change since `before` (the same
    // task's last run): "FLASH 4.1 KB / 256 KB (1.6%) +120 B".
    static std::string summary_of(const Outcome& o, const std::vector<SizeUsed>* before = nullptr);

private:
    bool gtest_line(std::string_view text);
    void test_result(std::string_view framework, std::string_view name, u8 result, std::string_view message = {});
    void test_case(std::string_view framework, std::string_view name);
    void test_case_end();
    void test_failure(std::string_view path, u32 line, u8 kind, std::string_view first);
    void test_failure_end();
    void tests_counted(u32 passed, u32 failed, u32 skipped);
    void outcome_changed();
    bool size_line(std::string_view text);
    bool timing_line(std::string_view text);
    std::vector<TestResult> results_;
    Outcome outcome_;
    u64 outcome_gen_ = 0;
    // The test the lines are about (as its framework names it), and how it
    // has gone so far (0: not said; a failure's message).
    std::string test_name_, case_framework_, case_message_;
    u8 case_result_ = 0;
    // A failure being read: its place, and what its framework says under it
    // (GoogleTest's expectation, Catch2's expression and expansion, doctest's
    // values), to the blank line that ends it.
    enum : u8 { kGoogleTest = 1, kCatch, kCatchSkip, kDoctest, kDoctestWarning };
    bool fail_ = false;
    u8 fail_kind_ = 0;
    u32 fail_line_ = 0, fail_lines_ = 0;
    std::string fail_path_, fail_message_;
    // What is read to its blank line and dropped: GoogleTest's reason for a
    // skip, what passed (Catch2 and doctest told to say each assertion).
    bool skip_ = false;
    // Catch2's heading over a test case: 1 after the dashes over its name, 2
    // after the name, 3 after the dashes under it, 4 after its place.
    u8 heading_ = 0;
    std::string heading_name_;
    // The counts: CTest's own when it ran the tests (its programs' counts
    // are not added to it), else the frameworks' added up.
    bool ctest_ = false, counted_ = false;
    u32 ctest_passed_ = 0, ctest_failed_ = 0, ctest_skipped_ = 0;
    std::string ctest_dir_;  // (the build folder of the CTest going on)
    u32 counted_passed_ = 0, counted_failed_ = 0, counted_skipped_ = 0;
    // Sizes: size's table or the linker's memory regions, under their heading.
    u8 size_table_ = 0;  // 1 size's, 2 the linker's
    // Timing: each clock's (nextpnr), its fastest and the frequency asked
    // for; Vivado's design summary; and the constraints file the output named.
    struct Clock {
        std::string name;
        double mhz = 0, wanted = 0;
        bool opposite = false;  // (its worst path is between opposite edges: its slack is not known)
        bool pass = true;
        bool last = false;  // the routed design's: a miss said as an error or a warning (the estimate after placement: "Info: ")
        bool error = false;  // nextpnr stopped for it ("ERROR: Max frequency ..."), rather than let it fail
    };
    std::vector<Clock> clocks_;
    std::vector<std::string> opposite_;  // (the clocks whose worst path, said before their frequency, is between opposite edges)
    u8 vivado_ = 0;  // 1 after its summary's heading, 2 after the dashes under it
    double wns_ = 0, tns_ = 0, whs_ = 0;  // (NaN: not said)
    u32 failing_ = 0;
    bool vivado_read_ = false;
    bool routed_ = false;  // ("Estimated Timing Summary", the router's own, before a summary is asked for: wns_, tns_ and whs_ are its)
    bool vivado_over_ = false;  // ("Exiting Vivado" after its last summary)
    bool timing_said_ = false;  // (Vivado's timing not met: said once a run)
    void vivado_timing_said();
    std::string constraints_;  // (as written)
    std::string summary_;

    std::vector<BuildProblem> found_;
    size_t count_ = 0;
    std::unordered_set<std::string> seen_problems_;  // (the same one again is not: a header's error, from each file that includes it)
};

// A place named in a line of text around byte `at`: "path:line[:col]" as
// compilers, CMake and make write them, or Python's File "path", line N.
// With `times`, also a time as simulators and testbenches print one (path
// empty, `time` set): a number and its unit ("93.00 ns", "0.124us",
// Icarus's "131500 (1ps)"), or a bare one after an @, in brackets, after
// "Time:" or "time=", or first on its line ("@ 50000", "[62500]", %t's
// "    73000 count"), which is in a dump's own unit. begin and end: the
// bytes it takes.
struct TextPlace {
    std::string path;
    u32 line = 0, col = 0;
    size_t begin = 0, end = 0;
    // A time: `digits` with `frac` of them after the point ("93.00": 9300
    // and 2), in units of mult * 10^exp seconds (unit), else bare.
    bool time = false, unit = false;
    u64 digits = 0;
    u32 frac = 0, mult = 1;
    i32 exp = 0;
};
bool place_in_text(std::string_view text, size_t at, TextPlace* out, bool times = false);

// The places at byte `at` whose path has spaces in it, as `text` may have
// them ("My Project/src/a.c:3", which place_in_text takes for
// "Project/src/a.c"): the location's word with one more word before it, two
// more, and so on. Which of them is a file is the caller's to look.
std::vector<TextPlace> places_with_spaces(std::string_view text, size_t at);

// Whether a build's output names a file, by its name alone: "main.c" in
// "src/main.c:3", "main.c.o" and "main.c", not in "domain.c" or "main.cpp".
bool output_names_file(std::string_view output, std::string_view name);

// A test program as `cargo test` names it before it runs it ("Running
// unittests src/lib.rs (target/debug/deps/app-0f3c)"): its source and its
// file's name, "src/lib.rs app-0f3c" ("": not such a line).
std::string cargo_program_name(std::string_view running);

// `go test`'s "--- FAIL: TestAdds/one (0.00s)": the test, how it went (a
// TestResult's result) and how long it took; and its line at a package's
// end ("ok  \tPACKAGE\t0.002s", "FAIL\t...", "?   \t..."). False: another line.
bool go_test_ended(std::string_view text, std::string_view* name, u8* result, double* seconds);
bool go_package_ended(std::string_view text, std::string_view* package, bool* failed);

// "a/./b/../c" as "a/c"; a leading "/" kept.
std::string tidy_path(std::string_view path);

// The file of pins a nextpnr command names (its --pcf, --lpf, -o xdc=...), as written; "": none.
std::string_view nextpnr_pins(std::string_view command);

// What follows the quote that opens a clock's name in nextpnr's "Max
// frequency for clock 'clk': 48.31 MHz (PASS at 12.00 MHz)" (its "Info: "
// left out); "": not such a line. With several clocks, the shorter names
// have spaces before their quote, so that the names end in one column.
inline std::string_view nextpnr_fmax(std::string_view line) {
    static constexpr std::string_view kHead = "Max frequency for clock ";
    if (!line.starts_with(kHead)) return {};
    const size_t quote = line.find_first_not_of(' ', kHead.size());
    return quote == std::string_view::npos || line[quote] != '\'' ? std::string_view() : line.substr(quote + 1);
}

// The clock a line of nextpnr's log says the worst path of ("Critical path
// report for clock 'clk' (negedge -> posedge):", its "Info: " left out),
// "": none; and whether that path is between opposite edges, when the
// clock's period less the path's delay is not its slack.
inline std::string_view nextpnr_path_clock(std::string_view line, bool* opposite) {
    static constexpr std::string_view kHead = "Critical path report for clock '";
    if (!line.starts_with(kHead)) return {};
    line.remove_prefix(kHead.size());
    const size_t q = line.find("' (");
    if (q == std::string_view::npos) return {};
    const std::string_view edges = line.substr(q + 3);
    *opposite = edges.starts_with("negedge -> posedge") || edges.starts_with("posedge -> negedge");
    return line.substr(0, q);
}

}  // namespace blit
