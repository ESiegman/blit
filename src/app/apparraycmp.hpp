#pragma once
// "Compare two arrays…", "Compare two live arrays…", "Compare an array in lower precisions…" and "Run
// a command in each number format…" (apparraycmp.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FormatFile;

class ArrayCmpFeature {
public:
    ArrayCmpFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, NotebookAccess& notebooks);
    ~ArrayCmpFeature();
    void compare_ask();
    void live_ask();         // two arrays of the running Python: a kernel's, or a paused program's
    void formats_ask();      // an array in full precision, and what lower ones made of it
    void formats_run_ask();  // a command run once in each number format, its results compared
    void formats_stop();
    bool busy() const;  // (those runs)

private:
    bool ask_python(const std::string& ask, std::function<void(const std::string&)> then);
    void live_run(const std::string& a, const std::string& b, const std::string& tol);
    void compare_run(const std::string& a, const std::string& b, const std::string& tol);
    struct Runs;
    void formats_run(const std::string& root, const std::string& command, const std::string& result, const std::string& formats);
    void formats_page(const std::string& full, const std::string& full_type, const std::vector<FormatFile>& files);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    NotebookAccess& notebooks_;
    std::string tol_, live_tol_;  // (the last tolerances typed)
    std::unique_ptr<Runs> runs_;
};

}  // namespace blit
