#pragma once
// "Show the ULP programs (ESP-IDF)" and "Watch the ULP's variables live"
// (appulp.cpp, over ulp.hpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

struct UlpReport;

class UlpFeature {
public:
    explicit UlpFeature(AppCore& core) : core_(core) {}
    void show();   // the ESP-IDF project's ULP programs, their variables and memory
    void watch();  // their shared variables in the live watch

private:
    bool read(UlpReport* r);
    AppCore& core_;
};

}  // namespace blit
