#pragma once
// DWARF (versions 2 to 5) read from its sections' bytes: a unit's header
// and own entry, its abbreviations, an attribute's value in every form,
// range lists, location lists and line tables. What asks for a place in
// the source (addrsrc.hpp) and what lists what the debug information holds
// (src/editor/debuginfo.hpp) are both made of it.
//
// Every read is checked against its section's bytes: a damaged unit gives
// nothing, never a read past its end. The bytes are the caller's, of an ELF
// or a Mach-O alike.
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit::dwarf {

// DWARF's numbers, those read here. (An entry's other tags and an
// expression's operations: src/editor/dwarfwords.cpp.)
inline constexpr u64 kTagInlined = 0x1d, kTagCompileUnit = 0x11, kTagSubprogram = 0x2e, kTagPartialUnit = 0x3c, kTagSkeletonUnit = 0x4a, kTagTypeUnit = 0x41;
inline constexpr u32 kAtName = 0x03, kAtStmtList = 0x10, kAtLowPc = 0x11, kAtHighPc = 0x12, kAtCompDir = 0x1b, kAtLanguage = 0x13, kAtAbstractOrigin = 0x31,
              kAtSpecification = 0x47, kAtRanges = 0x55, kAtCallColumn = 0x57, kAtCallFile = 0x58, kAtCallLine = 0x59, kAtLinkageName = 0x6e,
              kAtStrOffsetsBase = 0x72, kAtAddrBase = 0x73, kAtRnglistsBase = 0x74, kAtMipsLinkageName = 0x2007, kAtGnuAddrBase = 0x2133, kAtGnuRangesBase = 0x2132,
              kAtLocation = 0x02, kAtByteSize = 0x0b, kAtProducer = 0x25, kAtDwoName = 0x76, kAtGnuDwoName = 0x2130, kAtLoclistsBase = 0x8c;
enum : u32 {
    kFormAddr = 0x01, kFormBlock2 = 0x03, kFormBlock4 = 0x04, kFormData2 = 0x05, kFormData4 = 0x06, kFormData8 = 0x07, kFormString = 0x08,
    kFormBlock = 0x09, kFormBlock1 = 0x0a, kFormData1 = 0x0b, kFormFlag = 0x0c, kFormSdata = 0x0d, kFormStrp = 0x0e, kFormUdata = 0x0f,
    kFormRefAddr = 0x10, kFormRef1 = 0x11, kFormRef2 = 0x12, kFormRef4 = 0x13, kFormRef8 = 0x14, kFormRefUdata = 0x15, kFormIndirect = 0x16,
    kFormSecOffset = 0x17, kFormExprloc = 0x18, kFormFlagPresent = 0x19, kFormStrx = 0x1a, kFormAddrx = 0x1b, kFormRefSup4 = 0x1c,
    kFormStrpSup = 0x1d, kFormData16 = 0x1e, kFormLineStrp = 0x1f, kFormRefSig8 = 0x20, kFormImplicitConst = 0x21, kFormLoclistx = 0x22,
    kFormRnglistx = 0x23, kFormRefSup8 = 0x24, kFormStrx1 = 0x25, kFormStrx2 = 0x26, kFormStrx3 = 0x27, kFormStrx4 = 0x28, kFormAddrx1 = 0x29,
    kFormAddrx2 = 0x2a, kFormAddrx3 = 0x2b, kFormAddrx4 = 0x2c, kFormGnuAddrIndex = 0x1f01, kFormGnuStrIndex = 0x1f02, kFormGnuRefAlt = 0x1f20,
    kFormGnuStrpAlt = 0x1f21,
};
inline constexpr u32 kLnctPath = 1, kLnctDirectoryIndex = 2;
inline constexpr u64 kNone = ~0ull;

// A section's bytes, read from `at` with every read checked: past the end,
// a read gives 0 and the cursor is no longer ok (and stays at the end).
struct Cursor {
    std::string_view d;
    u64 at = 0;
    bool little = true;
    bool ok = true;

    u64 left() const { return at < d.size() ? d.size() - at : 0; }
    void fail() {
        ok = false;
        at = d.size();
    }
    u64 u(u32 n) {
        if (at > d.size() || n > d.size() - at) return fail(), 0;
        u64 v = 0;
        for (u32 i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>(d[at + (little ? i : n - 1 - i)])) << (8 * i);
        at += n;
        return v;
    }
    u64 uleb() {
        u64 v = 0;
        u32 shift = 0;
        for (;;) {
            if (at >= d.size()) return fail(), 0;
            const u8 b = static_cast<u8>(d[at++]);
            if (shift < 64) v |= static_cast<u64>(b & 0x7f) << shift;
            shift += 7;
            if (!(b & 0x80)) return v;
        }
    }
    i64 sleb() {
        u64 v = 0;
        u32 shift = 0;
        u8 b = 0;
        do {
            if (at >= d.size()) return fail(), 0;
            b = static_cast<u8>(d[at++]);
            if (shift < 64) v |= static_cast<u64>(b & 0x7f) << shift;
            shift += 7;
        } while (b & 0x80);
        if (shift < 64 && (b & 0x40)) v |= ~0ull << shift;
        return static_cast<i64>(v);
    }
    std::string_view cstr() {
        if (at >= d.size()) return fail(), std::string_view();
        const size_t nul = d.find('\0', at);
        if (nul == std::string_view::npos) return fail(), std::string_view();
        const std::string_view s = d.substr(at, nul - at);
        at = nul + 1;
        return s;
    }
    void skip(u64 n) {
        if (n > left()) return fail();
        at += n;
    }
};

// A NUL-ended string at an offset into a section of strings; "" past it.
inline std::string_view str_at(std::string_view s, u64 off) {
    if (off >= s.size()) return {};
    const std::string_view rest = s.substr(off);
    return rest.substr(0, std::min(rest.find('\0'), rest.size()));
}

struct Sections {
    std::string_view info, types, abbrev, str, line, line_str, str_offsets, addr, ranges, rnglists, loc, loclists;
};

// A unit's abbreviations: for each code, its tag, whether it has children,
// and its attributes' names and forms.
struct AbbrevTable {
    struct Spec {
        u32 name = 0, form = 0;
        i64 implicit = 0;
    };
    struct Entry {
        u64 tag = 0;
        bool children = false;
        bool set = false;
        u32 first = 0, count = 0;
    };
    std::vector<Entry> dense;  // by code, for the small codes compilers give
    std::unordered_map<u64, Entry> sparse;
    std::vector<Spec> specs;

    const Entry* find(u64 code) const {
        if (code < dense.size()) return dense[code].set ? &dense[code] : nullptr;
        const auto it = sparse.find(code);
        return it != sparse.end() ? &it->second : nullptr;
    }
    void read(std::string_view d, u64 off, bool little);
    u64 end = 0;  // (where the table read ended, past its last 0)
};

// What an attribute's value is.
struct Val {
    enum Kind : u8 { kNothing, kAddr, kConst, kSigned, kStr, kRef, kSecOff, kStrx, kAddrx, kRnglistx, kFlag, kBlock, kLoclistx, kSignature } kind = kNothing;
    enum Pool : u8 { kInline, kDebugStr, kLineStr, kElsewhere } pool = kInline;  // a string's: the section it is in, at `u`
    u64 u = 0;
    i64 s = 0;
    std::string_view str;  // (a block's: its bytes)
    bool constant() const { return kind == kConst || kind == kSigned; }
};

// A unit's header and what its own entry says.
struct Head {
    u64 offset = 0, end = 0, die = 0;  // (in its section: its header, past its end, its first entry)
    bool in_types = false;             // (that section is .debug_types, not .debug_info)
    u8 type = 1;                       // DW_UT_*: 1 compile, 2 type, 3 partial, 4 skeleton, 5 split compile, 6 split type
    u64 signature = 0, type_die = 0;   // a type unit's: its type's number, and where the type is
    u16 version = 0;
    u8 addr_size = 4;
    bool dwarf64 = false;
    u64 abbrev_off = 0;
    std::string_view name, comp_dir, producer, split;  // (split: the .dwo that has the rest of it)
    u64 language = 0;
    u64 low_pc = 0;
    u64 stmt_list = kNone;
    u64 str_offsets_base = 8, addr_base = 0, rnglists_base = 0, loclists_base = 0;
    bool rnglists_base_set = false;
    // A split unit's (-gsplit-dwarf), read from its .dwo's sections put after
    // the program's own: where its lists count from there. (In a DWARF 4 one,
    // its lists of places are written in a way of their own.)
    bool split_part = false;
    u64 loc_base = 0, ranges_base = 0;
    u64 split_ranges_base = 0;  // (what its .dwo's lists of ranges count from)
    bool mangled = true;  // its language's names may be mangled (as binutils has it: all but C's and the like; a unit that says none too)

    bool is_type() const { return type == 2 || type == 6; }
};

// A row of a line table, as its program makes it.
struct LineRow {
    enum : u8 { kStatement = 1, kBlock = 2, kPrologueEnd = 4, kEpilogue = 8, kEnd = 16 };
    u64 addr = 0;
    u32 file = 1, line = 1, col = 0, discriminator = 0;
    u8 flags = 0;  // (kEnd: the first address past a sequence, no row of its own)
};

// An entry of a location list: where something is while the program is in
// [lo, hi) (`always`: wherever none of the others says).
struct LocEntry {
    u64 lo = 0, hi = 0;
    bool always = false;
    std::string_view expr;
};

// Whether a language's names may be mangled, as binutils decides it.
bool mangled_language(u64 lang);
// A file's path from its folder's and its own name.
std::string join_path(std::string_view dir, std::string_view name);

class Reader {
public:
    Sections s;
    bool little = true;

    // (Kept once read: one thread at a time.)
    const AbbrevTable& abbrev(u64 off) const;

    u64 offset(Cursor& c, bool dwarf64) const { return c.u(dwarf64 ? 8 : 4); }

    // The unit at the cursor, which goes past it: its header alone. False at
    // the end, or where what is there is no unit's length; `fine` false for
    // one of a kind or version not read.
    bool next_unit(Cursor& c, bool in_types, Head* u, bool* fine) const;
    // What its own entry says; its code's ranges, as [lo, hi). False: it has none.
    bool own_entry(Head& u, std::vector<std::pair<u64, u64>>* code) const;
    // The section a unit is in, cut at its end.
    std::string_view bytes_of(const Head& u) const { return (u.in_types ? s.types : s.info).substr(0, u.end); }

    // An attribute's value, read in its form (with the unit's sizes); false
    // for a form not known, after which nothing more of the entry can be read.
    bool value(Cursor& c, u32 form, i64 implicit, const Head& u, Val* v) const;

    // An index's string and address, through the unit's bases.
    u64 strx_at(const Head& u, u64 index) const;  // where in .debug_str (kNone: nowhere)
    std::string_view strx(const Head& u, u64 index) const;
    u64 addrx(const Head& u, u64 index) const;
    std::string_view string(const Head& u, const Val& v) const { return v.kind == Val::kStr ? v.str : v.kind == Val::kStrx ? strx(u, v.u) : std::string_view(); }
    u64 address(const Head& u, const Val& v) const { return v.kind == Val::kAddrx ? addrx(u, v.u) : v.u; }

    // A range list, as pairs of [lo, hi): DWARF 5's (.debug_rnglists) or
    // before it (.debug_ranges); `base` the unit's base address.
    void range_list(const Head& u, const Val& v, u64 base, std::vector<std::pair<u64, u64>>* out) const;
    // The ranges an entry's code takes: low_pc and high_pc (an end, or a
    // length when a constant), or its ranges.
    void pc_ranges(const Head& u, const Val& low, const Val& high, const Val& ranges, std::vector<std::pair<u64, u64>>* out) const;
    // A location list: DWARF 5's (.debug_loclists) or before it (.debug_loc).
    void loc_list(const Head& u, const Val& v, std::vector<LocEntry>* out) const;
    // Where in their sections those lists are (kNone: nowhere).
    u64 range_list_at(const Head& u, const Val& v) const;
    u64 loc_list_at(const Head& u, const Val& v) const;

    // A unit's line table: its files (by the number its rows give: DWARF 5
    // from 0; before it, from 1, and 0 is the unit's own file), then each row
    // told in turn (`row` null: the files alone). `strings`: each string its
    // header takes from another section.
    void read_lines(const Head& u, std::vector<std::string>* files, const std::function<void(const LineRow&)>& row, const std::function<void(const Val&)>& strings = {}) const;

private:
    mutable std::unordered_map<u64, std::unique_ptr<AbbrevTable>> abbrevs_;
};

}  // namespace blit::dwarf
