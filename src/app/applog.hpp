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

struct LogEntry;
struct LogGiven;

class LogFeature {
public:
    LogFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status) {}
    void open();
    void file_open();  // "Read the file as a log"
    Doc* show(u64* id, LogGiven log);  // (PanelHost::log_show)
    void done();
    void shown();  // (each frame: what came for one on show is drawn, some times a second at most)
    int wait_ms() const;  // (until what has come is drawn; -1: nothing waits)
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    u64 fills() const;  // (the tests': how many times the tab in front has had its lines made)
    void wait(u64 n);

private:
    struct LogUi;
    void fill(Doc& d);
    void fill_table(Doc& d);
    bool table_key(Doc& d, SDL_Keycode key);
    void columns_ask(Doc& d);
    void entry_open(const LogEntry& e, const std::string& title);
    const LogEntry* entry_here(const Doc& d) const;
    void filter_ask(u64 id, const std::string& typed, const std::string& wrong);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    std::shared_ptr<LogUi> ui_;
};

}  // namespace blit
