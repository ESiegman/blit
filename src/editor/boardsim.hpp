#pragma once
// A board script on a simulator (boardrun.hpp has the script's side): a
// simulator is a BoardDriver, and a row of sim_kinds() says what it can do
// and how it is started. Renode (simrenode.cpp) runs the board made from
// the devicetree (simboard.hpp), asked over its monitor, and only when told
// to, so a run is the same each time; QEMU (simqemu.cpp) runs its own
// machine for that board, asked over QMP and its test socket, as time
// passes here. `blit --board-sim SCRIPT` runs a script in a terminal,
// printing what happens with the script's lines; the commands
// (appboardsim.hpp) start that. A simulator that is not here is named, and
// the others still run.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "boardrun.hpp"

namespace blit {

struct SimSetup {
    const DtTree* tree = nullptr;
    std::vector<const SimModels*> rows;
    const SimPlan* plan = nullptr;
    std::string elf;           // the program, a whole path
    int elf_machine = 0;       // its processor's number (EM_ARM...)
    bool wide = false;         // it is a 64-bit one
    std::vector<std::pair<u64, u64>> loaded;  // where its segments go: address, size
    std::string machine;       // QEMU's, as the script says it ("": the board's)
    std::string platform;      // Renode's own description of the board (a .repl), or a script that makes it and loads the program (a .resc), in place of the devicetree's
    std::string dir;           // a folder of the run's own
    const std::atomic<bool>* stop = nullptr;
};
// What the serial ports said: which of the plan's, and the bytes.
using SimHeard = std::vector<std::pair<size_t, std::string>>;

class BoardDriver {
public:
    BoardDriver() = default;
    BoardDriver(const BoardDriver&) = delete;
    BoardDriver& operator=(const BoardDriver&) = delete;
    virtual ~BoardDriver() = default;
    // The board made and its program loaded, the time 0. `notes`: what is to be said of it.
    virtual bool start(const SimSetup& setup, std::vector<std::string>* notes, std::string* why) = 0;
    // `said`: what the simulator's own monitor answered (kMonitor).
    virtual bool act(const SimAction& a, std::string* said, std::string* why) = 0;
    // The board run, to `until` at the most (ns); it may stop sooner, with what was said meanwhile.
    virtual bool run(u64 until, SimHeard* heard, std::string* why) = 0;
    virtual u64 now() const = 0;
    // From here on a gdb server of the simulator's runs the board, at this
    // port of this machine's: called once it is started, in place of run().
    virtual bool serve_gdb(u16 port, std::string* why) = 0;
    virtual bool alive() const = 0;
    virtual std::string title() const = 0;  // "Renode 1.17.1"
};
std::unique_ptr<BoardDriver> sim_renode();
std::unique_ptr<BoardDriver> sim_qemu();

struct SimKind {
    SimCan can;
    std::unique_ptr<BoardDriver> (*make)();
    std::vector<std::string> (*programs)(int elf_machine, bool wide);  // what it is started as, the first that is here
    const char* from;  // where it is to be had
};
const std::vector<SimKind>& sim_kinds();
bool sim_installed(const std::string& program);  // on the PATH

// A run's own folder, taken away after it.
struct SimFolder {
    std::string path;  // ("": none could be made)
    SimFolder();
    SimFolder(const SimFolder&) = delete;
    SimFolder& operator=(const SimFolder&) = delete;
    ~SimFolder();
};

// The simulators' own words, made and read apart from any socket.

// What Renode's monitor is told to do one action, on the board `b` ("": nothing).
// `uart`: which of the plan's ports a node is.
std::vector<std::string> renode_commands(const SimAction& a, const SimBoard& b, const std::function<int(int node)>& uart);
// Its answer to one command without the echo and the prompt; whether it is
// all there; and what went wrong ("": nothing).
std::string renode_answer(std::string_view raw, std::string_view command);
bool renode_ready(std::string_view raw);
std::string renode_error(std::string_view answer);
// "<0:41 0:54 1:0d >", as blit_board.cs says it, by port.
SimHeard renode_heard(std::string_view answer);
std::string renode_version(std::string_view banner);  // "1.17.1"
std::string sim_hex(std::string_view bytes);
// blit_board.cs.
std::string_view renode_board_source();

// A device in QEMU's object tree: a region of registers, and whose it is.
struct QemuRegion {
    u64 base = 0, size = 0;
    std::string path;  // the region's; its owner is the folder it is in
};
// The device at an address: the owner of the smallest region there ("": none).
std::string qemu_at(const std::vector<QemuRegion>& regions, u64 address);
struct QemuStart {
    std::string program, machine, elf, dir;
    int serials = 8;
    std::vector<std::string> devices;  // -device's
    bool bare = false;                 // no firmware of QEMU's own before the program (RISC-V)
};
std::vector<std::string> qemu_argv(const QemuStart& s);

// The files of a project that say its board, in the order they are looked for.
struct BoardSimAsk {
    std::string script;                  // a path
    std::vector<std::string> with;       // the simulators ("": the script's, or the first that is here)
    std::string elf, machine;
    std::vector<std::string> board;      // the devicetree's files
    std::string root;                    // the project's folder ("": where it is run)
    std::string repl;                    // only the board written, there
};
bool board_sim_args(const std::vector<std::string>& args, BoardSimAsk* ask, std::string* why);
std::vector<std::string> board_sim_argv(const BoardSimAsk& ask);

// The simulators a script names that blit does not have, added to its problems.
void sim_script_names(SimScript* s);

// A project's rows: its own .blit/simboard.json, then blit's. False, with why, where its own cannot be read.
bool sim_rows(const std::string& root, SimModels* own, std::vector<const SimModels*>* rows, std::string* why);

int board_sim_main(int argc, char** argv);

}  // namespace blit
