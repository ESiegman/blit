#pragma once
// "Profile with Coz: which lines would speed the program up (causal
// profiling)…" and "Open a Coz profile…" (appcoz.cpp): a feature of its
// own, through AppCore.
#include "appcore.hpp"

namespace blit {

class CozFeature {
public:
    explicit CozFeature(AppCore& core) : core_(core) {}
    void profile();
    void ended(const std::string& dir, const std::string& name, int status);
    void open_pick();
    void open(const std::string& path);

private:
    void run(const std::string& command, const std::string& cwd);
    AppCore& core_;
};

}  // namespace blit
