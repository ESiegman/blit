// What a task does and to what, the machine it is done on and why it may not
// be, and the task a switch to a target takes (destination.hpp).
#include <cstdio>
#include <string>
#include <vector>

#include "build.hpp"
#include "destination.hpp"

using namespace blit;

static int failed = 0;
static void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

static BuildTask task(const std::string& system, const std::string& name, const std::string& cmd = "true") {
    BuildTask t;
    t.system = system, t.name = name, t.cmd = cmd;
    return t;
}

static BuildTask board(const std::string& name, const std::string& flash) {
    BuildTask t = task("Run", name);
    t.config = true;
    t.board.set = true;
    t.board.flash = flash;
    return t;
}

static std::string words(const BuildTask& t) { return run_words(t, "app").both(); }

int main() {
    is("a build: the project's", words(task("CMake", "Build")), "Build app");
    is("with its configuration", words(task("CMake", "Build (release)")), "Build app (release)");
    is("its tests", words(task("CMake", "Test")), "Test app");
    is("a program run", words(task("CMake", "Run server")), "Run server");
    is("a run configuration", words(task("Run", "server")), "Run server");
    is("a command", words(task("Make", "make install")), "Run make install");
    is("a word that only starts as a verb does", words(task("Tasks", "Builder")), "Run Builder");
    is("nothing named", words(task("Tasks", "Build ")), "Run Build ");
    is("a board's run: flashed", words(board("fw", "openocd")), "Flash fw");
    is("an FPGA's: programmed", words(board("blinky", "openfpgaloader")), "Program blinky");
    BuildTask q = board("fw", "openocd");
    q.board.debug = "qemu";
    is("one run in QEMU: no board's", words(q), "Run fw");
    BuildTask f = task("PlatformIO", "Flash");
    f.action = "flash";
    is("a finder's flash", words(f), "Flash app");
    f.firmware = "sensor";
    is("of a firmware by its name", words(f), "Flash sensor");

    is("here", host_words("My Mac", HostNow::kHere), "My Mac");
    is("there", host_words("box", HostNow::kUp), "box");
    is("connecting", host_words("box", HostNow::kConnecting), "box (connecting)");
    is("offline", host_words("box", HostNow::kDown), "box (offline)");
    is("may start here", host_refuses("Run", "My Mac", HostNow::kHere, ""), "");
    is("may start there", host_refuses("Run", "box", HostNow::kUp, ""), "");
    is("not while connecting", host_refuses("Run", "box", HostNow::kConnecting, ""), "Still connecting to box: Run did not start, here or there");
    is("nor offline", host_refuses("the flash", "box", HostNow::kDown, "no route"), "box is not connected (no route): the flash did not start, here or there");
    is("the reason alone", host_refuses("", "box", HostNow::kDown, "no route"), "box is not connected (no route)");
    is("nor with no reason known", host_refuses("Run", "box", HostNow::kDown, ""), "box is not connected: Run did not start, here or there");

    std::vector<BuildTask> ts = {task("CMake", "Build"), task("Make", "make sim"), board("fw", "openocd"), board("blinky", "openfpgaloader"), task("Vivado", "Build bitstream", "vivado -mode batch -source build.tcl")};
    ts[0].def = true;
    ts[1].cwd = "fpga";
    const auto suits = [&](int current, TaskFor kind, const char* dir) { return std::to_string(task_suiting(ts, current, kind, dir)); };
    is("a board: its run configuration", suits(0, TaskFor::kChip, ""), "2");
    is("an FPGA: its run configuration", suits(0, TaskFor::kFpga, "fpga"), "3");
    is("its tool's task suits it already", suits(4, TaskFor::kFpga, ""), "-1");
    is("as does one in its folder", suits(1, TaskFor::kFpga, "fpga"), "-1");
    is("back to this machine: the default build", suits(3, TaskFor::kMachine, ""), "0");
    is("one chosen that suits is kept", suits(1, TaskFor::kMachine, ""), "-1");
    ts[2].missing = "openocd";
    is("one that cannot run is not taken", suits(0, TaskFor::kChip, ""), "-1");
    is("nor is there one in an empty list", std::to_string(task_suiting({}, -1, TaskFor::kMachine, "")), "-1");
    if (!failed) std::printf("destination: ok\n");
    return failed != 0;
}
