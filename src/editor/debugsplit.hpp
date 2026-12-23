#pragma once
// Debug information kept in part apart (-gsplit-dwarf): the program has a
// few words of each source file, its .dwo file the rest. Joined here, each
// section with the .dwo files' after the program's own, to be read as one.
#include <memory>
#include <string>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"
#include "dwarf.hpp"

namespace blit {

class DebugJoin {
public:
    explicit DebugJoin(const dwarf::Sections& own);
    // One .dwo's, for the unit that names it. False: it has none, or none read.
    bool add(const BinFile& dwo, u32 unit, bool little);
    // The sections as one (as long as this is kept).
    dwarf::Sections sections() const;
    // The unit that named the .dwo another unit is from, that one's header
    // told where its strings, lists and addresses are; ~0u: it is the
    // program's own. (Before its own entry is read.)
    u32 place(dwarf::Head* h, const std::vector<dwarf::Head>& named) const;

private:
    enum : u32 { kInfo, kTypes, kAbbrev, kStr, kStrOffsets, kLine, kLoc, kLoclists, kRnglists, kKinds };
    struct Part {
        u32 unit = 0;
        u64 from[kKinds] = {};
    };
    dwarf::Sections own_;
    std::string all_[kKinds];
    std::vector<Part> parts_;
};

// A debug section's name without its format's dressing ("debug_info" of
// ".debug_info", "__DWARF,__debug_info", ".zdebug_info", ".debug_info.dwo");
// "": it is not one.
std::string debug_section(std::string_view name);

}  // namespace blit
