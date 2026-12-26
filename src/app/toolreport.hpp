#pragma once
// A tool that measures a program by running it (Coz, Omniprobe): asked what
// to run (the program the Debug tab runs, else the one the build made), run
// as a task, what it wrote read as the task ends, or one written before, and
// shown as a report. What differs from tool to tool is its MeasureTool; what
// its file says is its feature's.
#include <functional>
#include <string>

#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct MeasureTool {
    const char* name;       // "Coz": its task's, and what it is called in messages
    const char* ask;        // the question, over the program and its arguments
    const char* here_only;  // said where the project is on another machine
    const char* running;    // said as it starts
    const char* wrote;      // what it writes, in a word: "profile"
    const char* open;       // the question for one written before
    const char* folder;     // where that is kept, in the project's state: "profile"
    const char* file;       // its name there
    const char* page;       // the report's
    // What runs it: writing to `out`, on `program` (both as sh reads them).
    std::string (*command)(const std::string& out, const std::string& program);
};

class ToolReport {
public:
    // (`open`: reads the file at `path`, and shows it.)
    ToolReport(const MeasureTool& tool, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, std::function<void(const std::string& path)> open)
        : tool_(tool), panels_(panels), status_(status), workspace_(workspace), build_(build), open_(std::move(open)) {}
    void start();
    // A task ended: its file read, where it is this tool's last run.
    void ended(const std::string& dir, const std::string& name, int status);
    void open_pick();
    // Its report, of the file at `path`, written and opened (false: it was
    // not, said). `report` gives its Markdown, for a project in `root`.
    bool show(const std::string& path, const std::function<std::string(const std::string& root)>& report);

private:
    void run(const std::string& command, const std::string& cwd);
    const MeasureTool& tool_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::function<void(const std::string& path)> open_;
    struct Last {
        std::string dir, name, out;  // the last run: its folder, its task's name, and where its file goes
    } last_;
};

}  // namespace blit
