#pragma once
// Whether the register maps, the RTL and the firmware of a project say the
// same of its registers: address, reset value, width and access. The maps
// (regspace.hpp) are what both sides are held against:
//   - the RTL, hand-written or generated, in any language rtlmodel.hpp has
//     a reader for (regagreertl.cpp): each register's module worked out
//     with the bus's address held at the register's (rtleval.hpp), so that
//     what a write there changes, how, what a read there gives and what a
//     reset leaves are asked of the logic and not of how it is written;
//   - the firmware (regagreefw.cpp): the constants and the structs its
//     headers describe the registers with, and what its code does with them.
// A register whose logic cannot be followed is said to be unchecked, with
// the reason, and nothing is claimed of it. Knows no window and no file:
// texts in, data out.
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "cdcsource.hpp"
#include "hdlindex.hpp"
#include "regsource.hpp"
#include "regspace.hpp"

namespace blit {

struct RegDiffer {
    enum class What : u8 { kAddress, kReset, kWidth, kAccess };
    What what = What::kAddress;
    std::string reg;      // "timer0.ctrl"
    std::string message;
    HdlPlace at;          // in the RTL or the firmware
    HdlPlace map;         // in the map
    std::vector<std::string> also = {};  // (other registers it is as true of: those moved with it, another instance's)
};
struct RegUnread {
    std::string reg;      // ("timer0": all of its registers)
    std::string why;
    HdlPlace at;          // (no file: no one place)
    HdlPlace map;
    size_t registers = 1;  // (how many it says it of)
};

// What one side says of the maps' registers.
struct RegSide {
    std::vector<RegDiffer> differ;
    std::vector<RegUnread> unread;
    std::map<std::string, HdlPlace> agree;  // the registers that were checked and agree, each with where
};
struct RegCounts {
    size_t differ = 0, agree = 0, unread = 0;  // registers
};
RegCounts reg_counts(const RegSide& s);

using RegStop = std::function<bool()>;
// `sources`: the design's files, each its path and text.
RegSide regs_in_rtl(const RegSpace& space, std::vector<std::pair<std::string, std::string>> sources, const RegStop& stop = {});
RegSide regs_in_firmware(const RegSpace& space, const std::vector<RegText>& files, const RegStop& stop = {});

// Both, as a page: how many agree, what differs, what was not checked and
// why. `rtl` and `firmware` null: the project has none. `shown`: a path as
// it is to be read; `link`: a place as a link's target.
std::string reg_agreement_page(const RegSpace& space, const RegSide* rtl, const RegSide* firmware, const std::function<std::string(const std::string&)>& shown,
                               const std::function<std::string(const HdlPlace&)>& link);
const char* reg_differ_word(RegDiffer::What w);  // "address"

// Where a register is in its map (line 0: its kind of file does not say;
// reg_map_lines finds those of what is told, in the texts of the maps).
HdlPlace reg_map_place(const RegSpace& space, const SvdRegister& r);
void reg_map_lines(const RegSpace& space, const std::function<std::string(const std::string&)>& text, RegSide* side);

}  // namespace blit
