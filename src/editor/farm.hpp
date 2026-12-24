#pragma once
// A board farm: boards on other machines that several people share, each
// reserved for a while, its power switched and its console reached through
// the farm's own program. A farm's software is a row of farm_kinds()
// (Labgrid: farmlabgrid.cpp; Jumpstarter: farmjumpstarter.cpp): the commands
// that list its boards and do each thing to one, and how what they print is
// read into FarmBoard. The rest (the tab, its keys: appfarm.cpp) knows no
// farm by name.
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct FarmBoard {
    std::string name;
    std::vector<std::string> aliases;
    std::string tags, comment;            // "board=nucleo-g474, rack=3"
    std::vector<std::string> parts;       // what of it can be reached: "NetworkPowerPort"
    enum Hold : u8 { kFree, kMine, kOther, kKept } hold = kFree;  // (kKept: nobody has it, and it is kept for who is next)
    std::string who;                      // who has it, or whom it is kept for
    std::string lease;                    // the farm's name for its reservation
    std::string queued;                   // and for mine of a board somebody else has ("": none)
    i64 until = 0;                        // when it ends (seconds since 1970; 0: not said)
    bool online = true;
};

// What a board can be asked for, in the order the tab lists it.
enum class FarmDo : u8 {
    kReserve,
    kWait,    // in line for one that somebody else has, and reserved once it is free
    kUnwait,  // out of that line
    kRelease,
    kConsole,
    kShell,
    kPowerOn,
    kPowerOff,
    kPowerCycle,
    kWrite,  // firmware
};
inline constexpr FarmDo kFarmDoes[] = {FarmDo::kReserve, FarmDo::kWait, FarmDo::kUnwait, FarmDo::kRelease, FarmDo::kConsole, FarmDo::kShell, FarmDo::kPowerOn, FarmDo::kPowerOff, FarmDo::kPowerCycle, FarmDo::kWrite};

struct FarmSettings {
    std::string coordinator;  // farm.coordinator ("": as the farm's program is set up)
    int minutes = 120;        // farm.lease_minutes, where a reservation has a length
};

struct FarmKind {
    const char* id;       // "labgrid": a board's address on the device desk starts with it
    const char* title;    // "Labgrid"
    const char* program;  // "labgrid-client"
    const char* install;  // how to have it: "pip install labgrid"
    // The sh script that says all of the farm's boards, and its answer read
    // (false: it did not say, *why its words).
    std::string (*list)(const FarmSettings& s);
    bool (*read)(std::string_view out, std::vector<FarmBoard>* boards, std::string* why);
    // The sh command that does one thing ("" this farm has no such thing);
    // `with`: a write's part (`parts`' answer) and file.
    std::string (*command)(const FarmBoard& b, FarmDo what, const FarmSettings& s, const std::string& part, const std::string& file);
    // Where a board has several parts firmware may be written by, the
    // command that says which, and its answer read; null: there is one way.
    std::string (*parts)(const FarmBoard& b, const FarmSettings& s);
    std::vector<std::string> (*parts_read)(std::string_view out);
};
std::span<const FarmKind> farm_kinds();
extern const FarmKind kFarmLabgrid, kFarmJumpstarter;

// The words for a thing done, as the tab's list has them: "Reserve it".
const char* farm_do_title(FarmDo what);
// Whether it is done in a terminal tab, to be typed in or watched; the rest
// say one line and are done.
bool farm_do_terminal(FarmDo what);
// Whether it writes to the board, or cuts its power.
bool farm_do_writes(FarmDo what);
// What a board can be asked for as it is now.
std::vector<FarmDo> farm_does(const FarmKind& kind, const FarmBoard& b, const FarmSettings& s);

// A farm as last heard.
struct FarmSeen {
    const FarmKind* kind = nullptr;
    bool there = true;  // (its program is installed)
    bool heard = false, looking = false;
    std::string why;    // it could not say
    std::vector<FarmBoard> boards;
};
struct FarmPage {
    struct Row {
        int farm = -1, board = -1;
    };
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<Row> rows;  // a line each
};
// (now: to say when a reservation ends as people do, "until 16:30".)
FarmPage farm_page(const std::vector<FarmSeen>& farms, i64 now);
std::string farm_until(i64 until, i64 now);

}  // namespace blit
