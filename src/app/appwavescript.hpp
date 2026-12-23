#pragma once
// What answers the wave tab's scripted rows (appwavescript.cpp): translators
// in Python and Lua, models in Python, MATLAB or Octave, and simulators'
// logs read for timing violations: a feature of its own, through the parts
// of AppCore it takes. The wave tab (wavetabs.cpp) asks; the lines it asks
// with are wavescript.hpp's.
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "buildaccess.hpp"
#include "pythonaccess.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "wavetabs.hpp"
#include "workspace.hpp"

namespace blit {

struct WaveLine;
struct WaveLineJob;

class WaveScriptFeature {
public:
    WaveScriptFeature(TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python, ScriptAccess& scripts, BuildAccess& build)
        : tasks_(tasks), status_(status), workspace_(workspace), python_(python), scripts_(scripts), build_(build) {}
    void ask(std::shared_ptr<WaveLineJob> job);  // (begun at the next tick: the wave tab holds the dump while it asks)
    void tick();
    bool busy() const { return !waiting_.empty() || !lua_.empty(); }
    u64 stamp(const WaveLine& l, const WaveLinePlace& at);
    std::vector<WaveLineChoice> choices(const WaveLine& like, const WaveLinePlace& at);
    bool make(const std::string& name, const WaveLinePlace& at, std::string* what, std::string* why);
    // A simulation's output kept for the dump it wrote ("timing run" reads
    // it), if it has timing violations (*any), or `anyway`; whether it was.
    bool keep_log(const WaveLinePlace& at, const std::string& text, bool anyway, bool* any);

private:
    // A question for Lua, as far as it has been answered.
    struct InLua {
        std::shared_ptr<WaveLineJob> job;
        size_t failed = 0;
    };
    struct Asked {
        std::shared_ptr<WaveLineJob> job;
        bool python = false;  // the project's Python has been looked for
    };
    void begin(const std::shared_ptr<WaveLineJob>& job, bool python_sought);
    void lua_step();
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    ScriptAccess& scripts_;
    BuildAccess& build_;
    std::deque<Asked> waiting_;
    std::deque<InLua> lua_;
};

}  // namespace blit
