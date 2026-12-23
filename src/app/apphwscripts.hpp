#pragma once
// Hardware for scripts (blit.hardware in Lua, luaapi_hardware.cpp): what
// they ask of a run configuration's board (flash it, reset it, read and
// write its memory), the devices they hold open (serial ports, instruments,
// meters, buses: hwlink.hpp), each had from the desk as any feature's are
// (devicedesk.hpp), and the runs of hardware tests (*.hw.lua, hwtests.hpp)
// for the Tests tab.
//
// Everything that writes to hardware asks twice whether it is armed for
// scripts: when the script asks (its user is told then), and again right
// before the write, which a build, a flash or a device being let go of may
// have put off.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "hwlink.hpp"
#include "hwtests.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class FlashFeature;
struct BuildTask;

class HwScriptsFeature {
public:
    HwScriptsFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, ScriptAccess& scripts, FlashFeature& flash);
    ~HwScriptsFeature();  // (every device let go of first: a meter stops powering its board)
    HwScriptsFeature(const HwScriptsFeature&) = delete;
    HwScriptsFeature& operator=(const HwScriptsFeature&) = delete;

    // What came of something asked, once, on the main thread: `why` "" and
    // what it gave as JSON ("" nothing), or what went wrong.
    using Answer = std::function<void(std::string why, std::string json)>;

    void boards(Answer done);   // the run configurations with a board, [{name, chip, port, ..., bench}]
    void devices(Answer done);  // the devices plugged into the machine, and who uses each
    // Of the board of the run configuration `board`:
    void flash(const std::string& board, bool force, Answer done);
    void action(const std::string& board, const std::string& id, Answer done);  // "reset", "halt", "resume"
    void read(const std::string& board, u64 at, u32 count, int bits, Answer done);  // [values]
    void write(const std::string& board, u64 at, const std::vector<u32>& values, int bits, Answer done);
    void symbol(const std::string& board, const std::string& name, Answer done);  // {address, size}, from its ELF

    // A device for a script, opened once whoever has it has let go: null,
    // and why, when a script has it already or a run configuration's
    // project is on another machine. Closed by whoever holds the link.
    std::shared_ptr<HwLink> open(HwLinkSpec spec, DeviceClaim claim, std::string* why);

    // The Tests tab's runs of hardware tests, one after another: `heard` told each thing they say.
    void tests_run(std::vector<HwTestRun> runs, std::function<void(const HwTestNews&)> heard);
    void tests_stop();
    void scripts_gone();  // (the Lua that ran them has ended: so have they)
    void tests_heard(const std::string& json);  // (from the Lua that runs them)

    bool busy() const;  // (the tests: something asked and not answered)

private:
    struct Ui;
    // The board's run configuration, or null and why.
    const BuildTask* config(const std::string& board, std::string* why);
    // A line for sh with the board's `part` borrowed for it.
    void command(const BuildTask& c, DevicePart part, const std::string& what, const std::string& cmd, const std::string& tool, DeviceAfter after,
                 std::function<void(std::string why, std::string out)> done);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    ScriptAccess& scripts_;
    FlashFeature& flash_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
