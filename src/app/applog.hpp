#pragma once
// The system log's tab: journalctl's or log stream's entries as they come,
// filtered; a log file read the same way (applog.cpp): a feature of its
// own, through AppCore.
#include <SDL3/SDL_events.h>

#include "appcore.hpp"

namespace blit {

class LogFeature {
public:
    explicit LogFeature(AppCore& core) : core_(core) {}
    void open();
    void file_open();  // "Read the file as a log"
    void done();
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    void wait(u64 n);

private:
    struct LogUi;
    void fill(Doc& d);
    AppCore& core_;
    std::shared_ptr<LogUi> ui_;
};

}  // namespace blit
