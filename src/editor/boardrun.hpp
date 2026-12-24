#pragma once
// A board script run (simscript.hpp). First a plan: the names it uses found
// in the devicetree, and all that the simulator it is to run on cannot do
// said at once, before anything starts. Then the run: given the time and
// what the firmware said on each serial port, it gives what is to be done
// to the board now (a level, bytes on a port, a fault), and keeps what holds
// for a while (a pin stuck, a device unplugged). Opens nothing and knows no
// simulator, so a test plays the board in a few lines.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "simboard.hpp"
#include "simscript.hpp"

namespace blit {

// What a simulator can do, beside pins, serial ports, memory and the
// supply, which each of them can (boardsim.cpp has a row for each).
struct SimCan {
    std::string_view name, title;
    bool parts = false;      // it runs the board made from the devicetree (SimBoard's parts), not one of its own
    bool registers = false;  // a register's bit can be stuck, and an I2C device's registers said
    bool bus_faults = false; // a device on an I2C bus can keep silent
};

// What is done to the board.
struct SimAction {
    enum Kind : u8 { kPin, kSend, kChannel, kRegister, kWrite, kDrop, kPlug, kStick, kFree, kPowerOff, kPowerOn, kMonitor } kind = kPin;
    u32 line = 0;
    int node = -1;      // a GPIO port, a serial port, a device on a bus
    u32 pin = 0;
    bool high = false;  // kPin, kStick; kPlug: in
    std::string text;   // kSend's bytes; kChannel's name; kRegister's bytes; kMonitor's command
    double value = 0;   // kChannel, kWrite
    u64 at = 0;         // kRegister; an address
    int bit = 0;        // of the byte at `at`
    u32 count = 0;      // kDrop
    bool operator==(const SimAction&) const = default;
};

struct SimPlan {
    struct Op {
        BoardStep step;
        int node = -1;           // as SimAction's
        int device = -1;         // of the script's own
        u32 pin = 0;
        bool active_low = false;
        size_t uart = 0;         // of `uarts`
        u64 at = 0;
        int bit = 0;
        std::vector<double> rows;
        std::vector<std::string> lines;
    };
    struct Pin {
        int node = -1;
        u32 pin = 0;
        bool active_low = false;
    };
    std::vector<int> uarts;      // the serial ports listened to, the console first
    std::vector<std::string> uart_names;
    std::vector<size_t> device_uart;  // the script's devices', of `uarts`
    std::vector<Pin> buttons;    // the board's, none of them pressed at the start
    std::vector<int> sensors;    // the devices on buses the script does something to
    std::vector<Op> ops;
    std::vector<SimDevice> devices;
    std::vector<SimProblem> problems;
};
struct SimLook {
    std::function<std::optional<u64>(const std::string&)> symbol;                 // a variable's address in the program
    std::function<bool(const std::string&, std::string* text, std::string* why)> read;  // a file the script names
};
SimPlan sim_plan(const SimScript& s, const DtTree& t, const std::vector<const SimModels*>& rows, const SimBoard& board, const SimCan& can, const SimLook& look);
// The board's own serial console ("" chosen by its tree): -1 none.
int sim_console(const DtTree& t, const std::vector<const SimModels*>& rows, std::string_view named);

class BoardRun {
public:
    explicit BoardRun(SimPlan plan);
    BoardRun(const BoardRun&) = delete;  // (what is due knows it by its place)
    BoardRun& operator=(const BoardRun&) = delete;

    void start(u64 now);
    void heard(size_t uart, std::string_view bytes, u64 now);  // (of the plan's `uarts`)
    void look(u64 now);  // (time has passed)
    u64 next() const;    // when something is due (~0: nothing is, but what is waited for)
    std::vector<SimAction> actions();  // (since the last)
    void stop(const std::string& why, u64 now);

    bool over() const { return over_; }
    bool passed() const { return over_ && !failed_; }
    bool powered() const { return powered_; }

    struct Said {
        enum Kind : u8 { kDone, kGood, kBad, kFirmware } kind = kDone;
        u64 at = 0;
        u32 line = 0;  // (of the script; 0: none)
        std::string text;
    };
    std::vector<Said> said();  // (since the last)

private:
    struct Level {
        bool high = false;
        std::optional<bool> stuck;
    };
    struct Heard {
        std::string text;       // all of it
        size_t from = 0;        // where the next `expect` looks from
        size_t shown = 0;       // what has been said of it
    };
    struct Playing {
        std::string buffer;     // what it heard and has not answered
        u32 drop = 0;
        bool out = false;       // unplugged
    };
    struct Never {
        size_t uart = 0;
        std::string text;
        u32 line = 0;
    };
    void say(Said::Kind kind, u32 line, std::string text, u64 now) { said_.push_back({kind, now, line, std::move(text)}); }
    void later(u64 when, std::function<void(u64)> what) { due_.emplace(when, std::move(what)); }
    void level(int node, u32 pin, bool high, u32 line);
    void stick(int node, u32 pin, std::optional<bool> high, u32 line);
    void channel(int node, const std::string& name, double value, u32 line);
    void send(size_t uart, std::string bytes, u32 line);
    void step(u64 now);     // the script's next, until one has to wait
    void run(const SimPlan::Op& op, u64 now);
    void feed(size_t op, size_t row, u64 now);
    void plug(const SimPlan::Op& op, bool in, u64 now);
    void show(size_t uart, bool all, u64 now);
    void finish(bool failed, u64 now);
    bool matched(u64 now);  // the `expect` waited for

    SimPlan plan_;
    std::vector<SimAction> actions_;
    std::vector<Said> said_;
    std::multimap<u64, std::function<void(u64)>> due_;
    std::map<std::pair<int, u32>, Level> pins_;
    std::map<std::pair<int, std::string>, double> channels_;  // the sensors', as last said
    std::vector<Heard> heard_;
    std::vector<Playing> playing_;
    std::vector<Never> never_;
    size_t at_ = 0;           // the step to do next
    bool waiting_ = false;    // for a time (a due_ ends it), or for `expect`
    bool expecting_ = false;
    u64 since_ = 0, asked_ = 0;  // when it began; when the `expect` waited for did
    u32 turn_ = 0;            // (an `expect`'s limit is for that one alone)
    bool powered_ = true, over_ = false, failed_ = false;
};

}  // namespace blit
