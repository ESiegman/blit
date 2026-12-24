#pragma once
// "Show the C++ module graph" and "Go to the imported module"
// (appcxxmodules.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "cxxmodules.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CxxModulesFeature {
public:
    CxxModulesFeature(BufferAccess& docs, PanelHost& panels, Status& status, TaskRunner& tasks, Workspace& workspace)
        : docs_(docs), panels_(panels), status_(status), tasks_(tasks), workspace_(workspace) {}
    void show();     // the C++20 module graph
    void go();        // the interface the import at the cursor names

private:
    // The units of the project read last, each with what tells whether its
    // file was written since: only those are read again. (Workers' own.)
    struct Read {
        std::mutex mutex;
        std::string root;
        std::map<std::string, std::pair<u64, CxxUnit>> units;  // by path, relative
    };
    static std::vector<CxxUnit> units_in(Read& read, const std::string& root, std::stop_token stop);
    static std::vector<CxxUnit> units_there(const std::string& root, const std::string& module, std::stop_token stop);
    // `look` on a worker, then `then` with the units it found, unless
    // something else was asked meanwhile. `what` is said until then.
    void look(const std::string& what, bool remote, std::function<std::vector<CxxUnit>(std::stop_token)> look, std::function<void(const std::vector<CxxUnit>&)> then);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    std::shared_ptr<Read> read_ = std::make_shared<Read>();
    u64 asked_ = 0;  // which of them is the one waited for
};

}  // namespace blit
