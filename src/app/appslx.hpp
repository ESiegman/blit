#pragma once
// "Show the Simulink model" and "Run the Simulink model (sim)"
// (appslx.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class SlxFeature {
public:
    explicit SlxFeature(AppCore& core) : core_(core) {}
    void show();  // a Simulink model's systems, read without Simulink
    void run();   // sim() in MATLAB, its logged signals plotted

private:
    void pick(std::function<void(const std::string&)> then);  // the .slx in front, else the project's
    AppCore& core_;
};

}  // namespace blit
