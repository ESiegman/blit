#pragma once
// The system log's tab: journalctl's or log stream's entries as they come,
// filtered; a log file read the same way (applog.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class LogFeature {
public:
    LogFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status) {}
    void open();
    void file_open();  // "Read the file as a log"
    void done();
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    void wait(u64 n);

private:
    struct LogUi;
    void fill(Doc& d);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    std::shared_ptr<LogUi> ui_;
};

}  // namespace blit
