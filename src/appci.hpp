#pragma once
// CI runs through gh, with their jobs, logs and artefacts, run again or
// cancelled (appci.cpp): a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <map>
#include <string>

#include "appcore.hpp"

namespace blit {

class CiFeature {
public:
    explicit CiFeature(AppCore& core) : core_(core) {}
    void runs();  // "CI: Show the runs" (GitLab's pipelines on GitLab)
    void show_run(i64 run, const std::string& title);  // a run's tab: its jobs, their steps and its artefacts
    bool key(const SDL_KeyboardEvent& k);
    void log(i64 run, i64 job, const std::string& title);
    void rerun(bool cancel);

private:
    void artefact(i64 run, const std::string& title, const std::string& name, u64 size, bool expired);  // (Enter on one)
    void artefact_read(i64 run, const std::string& title, const std::string& name, const std::string& dir);
    AppCore& core_;
    std::map<i64, u64> tabs_;            // (each run's tab, by its id)
    std::map<std::string, u64> logs_;    // (each job's log's tab, by its title)
};

}  // namespace blit
