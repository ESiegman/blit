#pragma once
// "Run the HLS C simulation", "Run HLS synthesis" and "Run the HLS C/RTL
// co-simulation" (apphls.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class HlsFeature {
public:
    explicit HlsFeature(AppCore& core) : core_(core) {}
    void clangd();              // a .clangd for an HLS project, with Vitis's include folder
    void step(int which);  // (HlsStep: 0 C simulation, 1 synthesis, 2 co-simulation)
    void show();

private:
    void show_in(const std::string& dir);
    AppCore& core_;
};

}  // namespace blit
