#pragma once
// "Simulate the board in Wokwi" and "Run a Wokwi scenario…" (appwokwi.cpp,
// over wokwi.hpp): a feature of its own, through AppCore.
#include <string>

#include "appcore.hpp"

namespace blit {

class WokwiFeature {
public:
    explicit WokwiFeature(AppCore& core) : core_(core) {}
    void run();
    void scenario();

private:
    bool ready(std::string* root);  // wokwi.toml and the token there
    AppCore& core_;
};

}  // namespace blit
