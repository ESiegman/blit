#pragma once
// A language whose lines' values are shown beside them as it is written
// (appproj.cpp): what of a file is run, and running it. Python's is in
// appproj.cpp, MATLAB's and Octave's in appprojmatlab.cpp. Calls are from
// the main thread.
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "common.hpp"

namespace blit {

class MatlabAccess;
class TaskRunner;
class Workspace;

// What is run: a function, called as an example says, or a whole script.
struct ProjTarget {
    std::string name;         // the function's ("": a script)
    u64 line = 0, last = 0;   // its lines, from 0
    std::string example;      // the call, where there is only one it can be
};

struct ProjAsk {
    std::string path, text, name, example;
    u64 line = 0;  // the function's
};

struct ProjValues {
    std::map<u32, std::string> values;  // (line from 0: what it says)
    std::string error;
    u32 error_line = 0;
    bool unfinished = false;  // the text could not be run at all: the values of the last that could stay
};

class ProjLanguage {
public:
    virtual ~ProjLanguage() = default;
    // What there is to run at a line: false, and why not.
    virtual bool target(const std::string& text, u64 line, ProjTarget* t, std::string* why) = 0;
    // Run, on a worker; `done` is called on the main thread.
    virtual void run(ProjAsk ask, std::function<void(ProjValues)> done) = 0;
    // How long typing pauses before it is run, and what is said as it is turned on.
    virtual u64 pause_ns() const = 0;
    virtual std::string limit() const = 0;
    // What the first run is waiting for ("": nothing worth saying), shown until there are values.
    virtual std::string waiting() const { return {}; }
    // Changes when what it runs with does (besides the text): it is run again.
    virtual u64 stamp() { return 0; }
    // Turned off: what it keeps running let go (on a worker, if that takes a moment).
    virtual void off() {}
};

std::unique_ptr<ProjLanguage> proj_matlab(TaskRunner& tasks, MatlabAccess& matlab, Workspace& workspace);

}  // namespace blit
