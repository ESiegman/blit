#pragma once
// "Compare two arrays…", "Compare an array in lower precisions…" and "Run
// a command in each number format…" (apparraycmp.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FormatFile;

class ArrayCmpFeature {
public:
    ArrayCmpFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace);
    ~ArrayCmpFeature();
    void compare_ask();
    void formats_ask();      // an array in full precision, and what lower ones made of it
    void formats_run_ask();  // a command run once in each number format, its results compared
    void formats_stop();
    bool busy() const;  // (those runs)

private:
    void compare_run(const std::string& a, const std::string& b, const std::string& tol);
    struct Runs;
    void formats_run(const std::string& command, const std::string& result, const std::string& formats);
    void formats_page(const std::string& full, const std::string& full_type, const std::vector<FormatFile>& files);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    std::string tol_;  // (the last tolerance typed)
    std::unique_ptr<Runs> runs_;
};

}  // namespace blit
