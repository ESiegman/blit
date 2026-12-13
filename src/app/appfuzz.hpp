#pragma once
// "Fuzz the design with coverage (Verilator)…" (appfuzz.cpp): a feature of
// its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class FuzzFeature {
public:
    explicit FuzzFeature(AppCore& core) : core_(core) {}
    void hdl_fuzz();  // "Fuzz the design with coverage (Verilator)…"
    void ended(const std::string& dir, const std::string& name, int status);

private:
    void hdl_fuzz_run(const std::string& top, double seconds);
    AppCore& core_;
};

}  // namespace blit
