#pragma once
// What a chip's interrupt controller, its memory protection and its DMA's
// descriptor rings are set to, read from the chip as a description of it
// says. The descriptions are data, not code: kBuiltIn in chiprules.cpp, JSON
// of the same form a project's own .blit/chip.json has (its rules are
// looked at first), so another controller, architecture or DMA engine is
// another entry. docs/embedded.md, "Describing a chip", has the form; the
// arithmetic in it is chipexpr.hpp's.
//
// Worked out against what has been read so far (ChipReads), and no more is
// asked for than what is used: each call says what it used and what it
// still lacks (ChipAsk), which the caller reads before it calls again. So
// a stopped board, a running one and a recording are read the same way.
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "chipexpr.hpp"
#include "common.hpp"
#include "regsource.hpp"

namespace blit {

// ---- what has been read

struct ChipWord {
    u64 address = 0;
    i64 pick = -1;  // (what the unit's select register held as it was read; -1: it has none)
    auto operator<=>(const ChipWord&) const = default;
};
struct ChipReads {
    std::map<ChipWord, std::optional<u32>> words;     // (none: it could not be read)
    std::map<std::string, std::optional<u64>> core;  // the core's registers, by the debugger's names; kChipWordSize
};
constexpr const char* kChipWordSize = "#word";  // (how many bytes the core's registers have)
struct ChipAsk {
    std::set<ChipWord> used, wanted;
    std::set<std::string> core_wanted;
    bool core_used = false;
    bool complete() const { return wanted.empty() && core_wanted.empty(); }
};

// ---- the descriptions

struct ChipNote {
    ChipExpr when;  // (empty: always)
    ChipWords say;
};
struct ChipRule {
    enum Kind : u8 { kInterrupts, kProtection, kRing };
    Kind kind = kInterrupts;
    std::string name;
    struct Register {
        std::string name;
        std::vector<std::string> at;  // "PERIPHERAL.REGISTER", "PERIPHERAL" (its base), either with "@0xADDRESS" for a chip whose SVD has it not
        bool optional = false;        // ("name?": the rule fits without it)
    };
    std::vector<Register> registers;
    std::vector<std::pair<std::string, ChipExpr>> let;
    std::map<std::string, ChipExpr, std::less<>> is;  // ("enabled", "start", "owner", ...: which there are, chiprules.cpp's kKeys)
    u32 most = 1;       // how many of them there are at most, each one `t`, while "if" holds
    ChipExpr each;
    ChipWords each_name;
    std::vector<ChipNote> notes, says;  // (of the whole; of a region or a descriptor)
    // Interrupts.
    bool high_first = false;  // (the higher level is the more urgent)
    std::string nests;        // on what condition one interrupts another ("": none)
    std::vector<ChipNote> held;
    struct Fixed {
        std::string name;
        i64 number = 0;
        std::map<std::string, ChipExpr, std::less<>> is;
    };
    std::vector<Fixed> fixed;  // (the core's own, beside the controller's)
    // Protection.
    enum Wins : u8 { kLast, kFirst, kNone };
    Wins wins = kLast;
    ChipExpr select;              // the address of the register that chooses the region
    std::vector<ChipExpr> shows;  // and of those that show the one it chose
    std::vector<std::pair<std::string, ChipExpr>> access;  // each mode's, the most privileged first
    struct Span {
        std::string name;
        ChipExpr start, size;
        bool over = false;  // (no region changes it)
        std::vector<ChipExpr> access;
    };
    std::vector<Span> spans;
    // Rings.
    bool transmit = false;
    std::string hardware = "the DMA", software = "the firmware";
};

// Rules read from JSON, added to `out`; false, with why, when it is not such a file.
bool chip_rules_read(const std::string& json, std::vector<ChipRule>* out, std::string* why);
// blit's own.
const std::vector<ChipRule>& chip_rules();

// What the rules may ask of a chip beside its registers' values, from its SVD (null: none).
struct ChipFacts {
    explicit ChipFacts(const RegIndex* chip = nullptr);
    std::string interrupt(i64 n) const;     // its name, "" for none
    std::string peripherals(u64 start, u64 end) const;  // those with their base in there ("GPIOA to GPIOK")
    const RegIndex* chip = nullptr;
    u32 irqs = 0, priority_bits = 0;
    std::unordered_set<u64> registers, reads_change;
};

// A rule that fits a chip, its registers found there.
struct ChipPlan {
    const ChipRule* rule = nullptr;
    std::map<std::string, u64, std::less<>> at;
};
// The first of a kind that fits (of rings: all that do); none yet while `ask` lacks something.
std::vector<ChipPlan> chip_plans(const std::vector<const ChipRule*>& rules, ChipRule::Kind kind, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask);

// ---- interrupts

struct ChipIrq {
    i64 number = 0;
    std::string name;
    bool own = false;  // (the core's, one of the rule's "fixed")
    bool enabled = false, pending = false, active = false;
    bool never = false;      // (its priority keeps it from ever being taken)
    u64 priority = 0;        // as the firmware sets it
    i64 level = 0;           // those of a more urgent level interrupt it
    u64 order = 0;           // among those of its level, the lower is taken first
    std::vector<std::string> held;  // what keeps it from being taken now
};
struct ChipIrqs {
    const ChipRule* rule = nullptr;
    struct Target {
        std::string name;  // ("context 1"; "" where there is one)
        std::vector<ChipIrq> irqs;  // the most urgent first
        std::vector<std::string> notes;
    };
    std::vector<Target> targets;
    size_t unread = 0;
};
// (`all`: those that are not enabled too.)
ChipIrqs chip_irqs(const ChipPlan& plan, bool all, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask);
// Whether a's level interrupts b's handler.
bool chip_preempts(const ChipRule& rule, const ChipIrq& a, const ChipIrq& b);

// ---- protection

enum : u8 { kMayRun = 1, kMayWrite = 2, kMayRead = 4 };
struct ChipProtection {
    const ChipRule* rule = nullptr;
    bool on = false;
    size_t count = 0;  // regions it has
    struct Region {
        size_t n = 0;
        u64 start = 0, end = 0;  // (the end is the first address past it)
        std::vector<u8> access;  // (a mode each)
        std::vector<std::string> says;
        std::vector<std::pair<u64, u64>> covers;  // (its parts that are off left out)
        bool decides = false;                     // (somewhere)
    };
    std::vector<Region> regions;  // those that are on
    struct Piece {
        u64 start = 0, end = 0;
        std::vector<u8> access;
        int region = -1;    // the one that decides (an index of `regions`)
        int span = -1;      // or the rule's span; neither: nothing does
        bool clash = false; // (two regions, which the unit refuses)
    };
    std::vector<Piece> pieces;  // the address space, from its lowest address
    std::vector<std::string> notes;
    size_t unread = 0;
};
ChipProtection chip_protection(const ChipPlan& plan, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask);
// The select register's address, where the unit has one.
std::optional<u64> chip_select(const ChipPlan& plan, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask);

// ---- DMA descriptor rings

struct ChipRing {
    const ChipRule* rule = nullptr;
    std::string name;
    u64 head = 0, size = 0;
    struct Entry {
        u64 at = 0;
        bool read = false, hardware = false;
        std::optional<u64> buffer, length;
        std::vector<std::string> says;
    };
    std::vector<Entry> entries;
    enum End : u8 { kCloses, kEnds, kJoins, kCut, kUnread };
    End end = kEnds;
    size_t joins = 0;            // (kJoins: the entry the last leads back to)
    std::optional<u64> now;      // the descriptor the DMA is at
    size_t hardware = 0;         // how many are the DMA's
    std::vector<std::string> notes;
};
// Each ring of a rule's that is set up, from the registers that hold where it starts.
std::vector<ChipRing> chip_rings(const ChipPlan& plan, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask);
// One whose first descriptor is told.
ChipRing chip_ring(const ChipPlan& plan, u64 head, const ChipFacts& facts, const ChipReads& reads, ChipAsk* ask);
constexpr size_t kChipRingMost = 1024;

}  // namespace blit
