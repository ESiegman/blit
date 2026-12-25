#pragma once
// A Simulink model (.slx) read without Simulink: a zip (Open Packaging
// Conventions) whose simulink/blockdiagram.xml names the model and whose
// simulink/systems/system_*.xml hold each system's blocks (type, name,
// parameters, a subsystem's own system) and lines (each from a block's
// output port to one or more blocks' input ports, branches and all). An
// older model keeps its systems inline in blockdiagram.xml: read too. What
// a type of block has where a block of it says nothing is in the model's
// defaults. (How its values flow: slxflow.hpp; its page: slxpage.hpp.)
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

bool is_slx_path(std::string_view path);

struct SlxBlock {
    std::string sid, name, type;
    std::vector<std::pair<std::string, std::string>> params;  // (Position and the like left out)
    std::string system;  // a subsystem's: the system it holds ("system_3")
};
struct SlxLine {
    std::string src, dst;  // "SID#out:1", "SID#in:2"
};
struct SlxSystem {
    std::string id;    // "system_root", "system_3"
    std::string path;  // "model/Controller"
    std::vector<SlxBlock> blocks;
    std::vector<SlxLine> lines;
};
struct SlxModel {
    std::string name;
    std::vector<SlxSystem> systems;  // the root first, then as reached
    std::map<std::string, std::map<std::string, std::string>> defaults;  // a type of block: each parameter's
};

// From the model's parts (their path in the zip, their XML).
SlxModel slx_from_parts(const std::map<std::string, std::string>& parts, const std::string& name);
// From its bytes; false, and why, if it is not one.
bool slx_read(std::string bytes, const std::string& name, SlxModel* out, std::string* why, u64 most = 256u << 20);

}  // namespace blit
