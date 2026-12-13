#pragma once
// "Show the schematic (KiCad)" and "Check the schematic against the CubeMX
// pins (KiCad)" (appkicad.cpp, over kicad.hpp): a feature of its own,
// through AppCore.
#include <functional>
#include <string>

#include "appcore.hpp"

namespace blit {

struct KicadDesign;

class KicadFeature {
public:
    explicit KicadFeature(AppCore& core) : core_(core) {}
    void show();   // the KiCad schematic drawn (kicad-cli), its parts and nets
    void check();  // its MCU's pins against the CubeMX project's
    bool busy() const { return busy_ > 0; }  // (kicad-cli running)

private:
    void root(std::function<void(const std::string&)> then);
    void design(const std::string& sch, bool svg, std::function<void(const KicadDesign&, bool cli, const std::string& svg_dir)> then);
    AppCore& core_;
    u64 problems_ = 0;  // (its set in the Problems list)
    u32 busy_ = 0;
};

}  // namespace blit
