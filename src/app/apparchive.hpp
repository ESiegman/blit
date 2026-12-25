#pragma once
// "Extract the archive chosen in Files to…" (apparchive.cpp): a feature of
// its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <set>
#include <stop_token>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

struct Archive;

class ArchiveFeature {
public:
    ArchiveFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status) {}
    void open_file(const std::string& path);
    void extract_to(const std::string& path);
    void extract_run(const std::string& file, const std::string& inner, std::string dir);  // (the folder chosen)
    bool busy() const { return errands_ > 0; }  // (taking out under way, for the tests)

private:
    void extract_go(const std::shared_ptr<const Archive>& a, const std::string& inner, const std::string& dir, std::set<std::string> leave);  // (leave: those there already that are not written over)
    void errand(bool far, std::function<std::function<void()>(std::stop_token)> work);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    u32 errands_ = 0;
};

}  // namespace blit
