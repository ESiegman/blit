#pragma once
// "Rerun the simulation on each save (on or off)" and "Open the last run's
// waves" (appsim.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class SimFeature {
public:
    explicit SimFeature(AppCore& core) : core_(core) {}
    void on_save_toggle();  // "Rerun the simulation on each save (on or off)"
    void saved(const std::string& path);
    void ended(u64 term, const std::string& dir, const std::string& cmd, i64 started);
    void sync();
    void last_waves();
    bool busy() const;

private:
    struct SimUi;
    AppCore& core_;
    std::shared_ptr<SimUi> simui_;  // (made the first time)
};

}  // namespace blit
