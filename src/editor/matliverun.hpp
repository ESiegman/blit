#pragma once
// The MATLAB or Octave that live values are worked out in: one of their
// own, kept at its prompt between runs (MATLAB takes ten seconds and more
// to start), and confined (confine.hpp), so that nothing it is given to run
// changes a file. It is not the MATLAB of the command window, so nothing
// changes that one's workspace either: a run is given a copy of the
// variables it names, in a file.
//
// Calls wait, and are for a worker thread, one at a time (a lock sees to
// that). What is run is matlive_plan's copy; blit_live.m answers.
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "process.hpp"

namespace blit {

// What runs MATLAB's language, a row each (matliverun.cpp).
struct MatliveEngine {
    const char* name = "";
    bool octave = false;      // told what it is to run on its input, not by an option
    bool interrupts = false;  // Ctrl+C leaves it at its prompt (else it is ended, and another started)
    int start_ms = 0;         // to be ready
    int grace_ms = 0;         // to be back at its prompt after a Ctrl+C
    std::vector<std::string> args;
    std::vector<std::string> own;  // the folders in the home it writes in for its licence
    std::vector<std::string> temporary;  // on a Mac, how its names begin in the system's temporary folder (confined_argv)
};

const std::vector<MatliveEngine>& matlive_engines();

struct MatliveProgram {
    const MatliveEngine* engine = nullptr;
    std::string program;
};
// Those installed here, MATLAB (the project's) first.
std::vector<MatliveProgram> matlive_programs();
// The one for a text (null: none installed): Octave for what only it can read, where there is one.
const MatliveProgram* matlive_program(const std::vector<MatliveProgram>& all, std::string_view text);

struct MatliveRun {
    std::string name;       // the copy's (MatliveAsk::run_name)
    std::string code;
    std::string path;       // the file it is a copy of: it runs in that one's folder
    std::string variables;  // a MAT-file ("": none)
    std::string paths;      // a file with the search path to have ("": its own)
};
struct MatliveSaid {
    std::string record;  // for matlive_values
    bool gone = false;   // it ended the program (an `exit`)
    std::string why;     // it was not run at all ("" it was)
};

class MatliveRunner {
public:
    // `folder`: its own, made here and taken away with it. `cwd`: the
    // project's, whose startup.m (or .octaverc) it starts with. `blit`: this
    // program's path.
    MatliveRunner(MatliveProgram program, std::string folder, std::string cwd, std::string blit);
    ~MatliveRunner();
    MatliveRunner(const MatliveRunner&) = delete;
    MatliveRunner& operator=(const MatliveRunner&) = delete;

    const MatliveProgram& program() const { return program_; }
    const std::string& folder() const { return folder_; }
    // Started, if it is not running, and at its prompt: false, and why not.
    bool ready(std::stop_token stop, std::string* why);
    // Run, and stopped when a second is over: back within it whatever the
    // code does (what it takes to stop is waited for by the next call).
    MatliveSaid run(const MatliveRun& r, std::stop_token stop);

private:
    bool start(std::stop_token stop, std::string* why);
    void end();
    bool send(const std::string& line);
    // Until it says `mark` (true), ends, or the time is up.
    bool wait_for(const std::string& mark, i64 until_ms, std::stop_token stop);

    std::mutex mu_;
    MatliveProgram program_;
    std::string folder_, cwd_, blit_;
    Process p_;
    long pid_ = 0;        // its own (p_.pid may be the script that started it)
    std::string out_;     // what it said, not looked at yet
    std::string last_;    // its last words, for why it ended
    std::string owed_;    // a run told to stop, which has not said yet that it has
};

}  // namespace blit
