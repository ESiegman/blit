#pragma once
// A simulation held at a statement by whichever simulator runs it, through
// one interface: told where to stop and to go on, asked what the design
// holds while it is stopped. One driver per way of stopping (simstop.hpp's
// SimWay). POSIX.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "process.hpp"
#include "simstop.hpp"

namespace blit {

struct SimRunning {
    SimWay way = SimWay::kNone;
    std::string dir;      // blit's own folder for the run: the pipes, the waves
    std::string command;  // the shell command that starts the simulator, held or at its prompt
    std::string top;
    const ProbeDesign* design = nullptr;
    std::function<void(std::string_view)> output;  // what the design and its simulator print
};

class SimDriver {
public:
    virtual ~SimDriver();

    virtual bool start(std::string* why) = 0;
    // What to wait on for more to hear.
    virtual std::vector<int> fds() const = 0;
    enum class Heard : u8 { kNothing, kStopped, kEnded };
    virtual Heard hear(SimStop* stop) = 0;
    // On from where it is held (the first time: from the start), to the
    // next of the sites armed, or the very next statement.
    virtual void go(bool every, const std::vector<bool>& armed) = 0;
    // Asked to hold at its next statement; false: it cannot be while it runs.
    virtual bool pause() = 0;

    // ---- while it is held
    // What an instance or a block has ("": the tops).
    virtual std::vector<SimObject> list(const std::string& scope) = 0;
    virtual bool value(const std::string& path, SimObject* out) = 0;
    virtual std::vector<SimObject> elements(const std::string& path, int from, int count);
    // Every process, at the statement it is at.
    virtual std::vector<SimPlace> processes() = 0;
    // An expression in the design's own language worked out by the simulator
    // where it is held. False with `why` empty: this one works out none.
    virtual bool expression(const std::string& text, std::string* value, std::string* why);
    // The waves' file, written as far as here ("": there is none).
    virtual void flush() {}

    // Ended, held or not; its exit status once it has.
    void quit();
    int status() const { return status_; }

protected:
    bool launch(const SimRunning& r, bool talks, std::string* why);
    void reap();
    Process p_;
    int status_ = 0;
};

std::unique_ptr<SimDriver> sim_driver(const SimRunning& r);

}  // namespace blit
