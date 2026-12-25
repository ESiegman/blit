#pragma once
// The project's Python (apppython.cpp): one for each project folder and
// subproject, found on a worker and kept; everything that runs Python takes it
// ("Choose the project's Python…", "Find the project's Python again"): a
// feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "lspaccess.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct Doc;

// A project's Python, as found (apppython.cpp). For a folder on another
// machine, the root is its whole path (ssh://host/...) and the rest are as
// that machine names them.
struct PyFound {
    std::string root;      // the folder it is the Python of: the project's, or a subproject's in it
    std::string from;      // what chose it: "chosen", "pinned", ".venv", "venv", "uv", "conda NAME", "PATH" ("": nothing, the folder not reached)
    std::string command;   // the words that run it, for a shell (a path quoted)
    std::string console;   // the Python console's: IPython where its environment has it, else the same
    std::string exe;       // the interpreter itself (sys.executable): what language servers are told
    std::string version;   // "3.12.4" ("" when it would not say)
    bool debugpy = false;  // it has debugpy of its own
    std::string missing;   // what would run it is not installed: "python3 is not installed on this Mac" ("": it is)
    bool operator==(const PyFound&) const = default;
};

class PythonFeature {
public:
    struct PyUi;
    PythonFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, LspAccess& code, PythonAccess& python)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), code_(code), python_(python) {}
    ~PythonFeature();
    bool busy() const;
    // A folder's, if it is known (else it is looked for, and gen() counts up
    // when it comes); `then` run once it is known (at once, if it is); the
    // same from a worker thread, which waits for it: the words that run it
    // there.
    std::optional<PyFound> known(const std::string& dir);
    void when(const std::string& dir, std::function<void()> then);
    static std::string wait_for(const std::shared_ptr<PyUi>& py, const std::string& dir, const std::string& top, PyFound* found = nullptr);
    std::string top_of(const std::string& dir) const;
    std::shared_ptr<PyUi>& ui();
    void sync();
    void heard(const std::string& dir);  // (something changed on disk in it)
    void again(bool full);                // every folder's looked at again (full: its interpreter asked again too)
    void pin();                           // (blit.opt.python.interpreter changed)
    void choose();
    std::string status_text(const Doc& d, bool* missing = nullptr);  // (missing: what would run it is not installed, and that is what it says)
    std::string session_text(const std::string& folder);
    void session_take(const std::vector<std::pair<std::string, std::string>>& chosen);
    // debugpy for a program's folder: the project's Python's own, or blit's
    // copy fetched for that machine; false while that is being had (then
    // `then` runs). adapter: the command that starts debugpy's adapter.
    bool debug_ready(const std::string& dir, std::function<void()> then);
    std::string adapter(const std::string& dir, std::string* python);
    std::string debugpy_why(const std::string& remote);
    std::string debugpy_at(const std::string& dir);  // blit's copy, for a folder's Python that has none of its own ("": it has, or there is none)
    std::string dump();
    void settle();
    u64 gen() const { return gen_; }

private:
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
    PythonAccess& python_;
    u64 gen_ = 1;  // counts up whenever a folder's Python has been found (or found to be another)
    std::shared_ptr<PyUi> pyui_;  // (made the first time a folder's Python is asked for)
};

}  // namespace blit
