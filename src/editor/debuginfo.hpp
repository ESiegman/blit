#pragma once
// What a program's debug information holds, read whole from a file the
// binary inspector has open (binfile.hpp; an ELF or a Mach-O alike, DWARF 2
// to 5): the source files it was made from and how many bytes each one adds,
// the types with their members and the room lost between them, the
// variables and functions with where each is, and the line tables.
//
// read() goes through every entry once, off the main thread, and keeps a
// list of each kind; what one of them holds (a type's members, a function's
// variables and their places, a file's line table) is read when it is
// asked for. Those questions are for one thread at a time; the lists are
// const and any thread's.
#include <array>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"
#include "dwarf.hpp"

namespace blit {

// What the debug information's sections are for.
enum class DebugPart : u8 { kEntries, kLines, kNames, kPlaces, kOther };
inline constexpr size_t kDebugParts = 5;
const char* debug_part(DebugPart p);  // "entries", "lines"

struct DebugUnit {
    std::string name;  // its source file, as the compiler was given it, with its folder
    std::string dir, producer, language;
    std::string split;  // the .dwo file that has the rest of it ("": none)
    u16 version = 0;
    bool missing = false;  // (and that is not found)
    bool joined = false;   // read from a .dwo: `owner` is the unit that named it
    bool types = false;   // a type kept once for all that use it, not a source file's own
    u32 owner = 0;        // the unit it is counted with (itself, but for a type's)
    u64 at = 0, size = 0;
    std::vector<std::pair<u64, u64>> code;  // [lo, hi)
    u64 code_size = 0;
    std::array<u64, kDebugParts> bytes{};  // what it adds of each part (with its types': 0 in those)
    u64 total() const;
};

// A run of a debug section that one source file added (`unit`), several use,
// or that is no one file's.
struct DebugSpan {
    static constexpr u32 kShared = ~0u - 1, kNobody = ~0u;
    u64 at = 0, size = 0;
    u32 unit = kNobody;
};
struct DebugSection {
    u32 section = 0;  // of the file it was read from
    std::string name;
    DebugPart part = DebugPart::kOther;
    u64 size = 0, stored = 0;      // its bytes; what they take in the file (less, packed)
    std::vector<DebugSpan> spans;  // all of it, in order
};

struct DebugType {
    enum Kind : u8 { kStruct, kClass, kUnion, kEnum, kTypedef, kBasic, kOther } kind = kOther;
    std::string name;  // with its namespaces
    u64 size = 0;
    u64 entry = 0;     // (where it is described: DebugInfo's to read)
    u32 unit = 0, file = 0, line = 0;
    u32 copies = 1;    // how many times it is described
    bool declared = false;  // only its name is known here
};
const char* debug_kind(DebugType::Kind k);

struct DebugVariable {
    std::string name;
    u64 entry = 0;
    u64 addr = 0;
    u32 unit = 0, file = 0, line = 0;
    bool thread = false;    // `addr` is into each thread's storage
    bool exported = false;  // other files see it
};

struct DebugFunction {
    std::string name;
    u64 entry = 0;
    u64 addr = 0, size = 0;  // (its code's first run; all of it)
    u32 unit = 0, file = 0, line = 0;
};

// A type's member, a base, an enumerator, or room nothing uses.
struct DebugMember {
    enum Kind : u8 { kMember, kBase, kStatic, kEnumerator, kHole } kind = kMember;
    std::string name, type;
    u64 at = 0, size = 0;  // (an enumerator's value: `at`, signed)
    u32 bit = 0, bits = 0;  // a bit field's: from its byte's lowest bit; how many
    u64 of = 0;             // its type's entry (0: none)
    u32 line = 0, file = 0;  // where it is declared (0: not said; DebugInfo::path, with its type's unit)
    bool shared = false;    // a virtual base: the whole object has one, whoever else has it as theirs
    u64 back = 0;           // (how far it is is kept in the virtual table, so many bytes before its functions)
};

// A type's function, as the type says it.
struct DebugMethod {
    static constexpr u64 kNoSlot = ~0ull;
    std::string name, linkage;  // ("~Shape"; "" where it is not said)
    u32 file = 0, line = 0;
    bool overrides = false;     // it is virtual
    bool pure = false;
    u64 slot = kNoSlot;         // which of its virtual table's (kNoSlot: not said)
};

// A variable or parameter of a function, or a function inlined there, whose
// own are after it, one deeper.
struct DebugLocal {
    enum Kind : u8 { kParameter, kVariable, kConstant, kInlined } kind = kVariable;
    std::string name, type;
    u32 depth = 0, line = 0;
    struct Place {
        u64 lo = 0, hi = 0;
        bool always = true;
        std::string where;
        u32 base = ~0u;  // it is in memory, `from` bytes on from what this register has (its DWARF number; ~0u: elsewhere)
        i64 from = 0;
        bool itself = true;  // (false: it is worked out from what is there)
    };
    std::vector<Place> places;  // where it is, and while the program is in what code
};

struct DebugLine {
    dwarf::LineRow row;
    u64 size = 0;  // of the code from it to the next
};

class DebugJoin;

// A .dwo file by the folder and name a program has for it; null: not there.
using DebugSplit = std::function<std::shared_ptr<const BinFile>(const std::string& dir, const std::string& name)>;

class DebugInfo {
public:
    // `dwo`: gives the .dwo files a program names (null: they are left out).
    // Null, and why, when the file has none or it is not one read.
    static std::shared_ptr<const DebugInfo> read(std::shared_ptr<const BinFile> f, std::stop_token stop, std::string* why, const DebugSplit& dwo = {});
    // Whether a file has any (its sections' names alone looked at).
    static bool has(const BinFile& f);

    const BinFile& file() const { return *file_; }
    const std::vector<DebugUnit>& units() const { return units_; }
    const std::vector<DebugSection>& sections() const { return sections_; }
    const std::vector<DebugType>& types() const { return types_; }
    const std::vector<DebugVariable>& variables() const { return variables_; }
    const std::vector<DebugFunction>& functions() const { return functions_; }
    u64 total() const;                                       // the sections' bytes
    std::array<u64, kDebugParts> shared() const { return shared_; }  // several files'
    std::array<u64, kDebugParts> nobody() const { return nobody_; }  // no one file's

    // The source file whose code or variable is at an address (~0u: none).
    // `end`: up to where that answer holds.
    u32 unit_at(u64 addr, u64* end = nullptr) const;
    // An address of the debug information's in the file's own terms: the
    // section it is in (~0u: none) and the address that section has it by.
    // (An object's sections are all at 0 until it is linked: they are told
    // apart here by addresses of their own.)
    u32 section_of(u64 addr, u64* own) const;
    u64 address_in(u32 section, u64 own) const;  // and back
    std::string place(u64 addr) const;           // "0x20000010", an object's ".bss + 0x10"

    // ---- One thread at a time.
    std::string path(u32 unit, u32 file) const;  // ("" none)
    std::string type_of(u64 entry) const;        // a variable's type, in words
    u64 size_of(u64 entry) const;                // a variable's, by its type
    u64 align_of(const DebugType& t) const;      // what a type's address is a multiple of (alignas and the like counted)
    u64 align_at(u64 entry) const { return align_of_type(entry, 0); }  // the same of the type an entry is
    std::string where(const DebugVariable& v) const;
    std::vector<DebugMember> members(const DebugType& t, u32 deep = 0) const;
    std::vector<DebugMethod> methods(const DebugType& t) const;
    std::vector<DebugLocal> locals(const DebugFunction& f) const;
    std::string frame(const DebugFunction& f) const;  // what "frame" is in its places ("" not said)
    std::vector<DebugLine> lines(u32 unit) const;
    const DebugType* type_at(u64 entry) const;  // the type an entry is, or is another name of (null: none kept)

private:
    struct Entry;
    struct Walk;
    DebugInfo() = default;
    void load(std::stop_token stop, const DebugSplit& dwo);
    void units(const std::vector<dwarf::Head>& named = {});
    bool read_entry(u64 at, Entry* e) const;
    dwarf::Val attribute(const Entry& e, u32 name, u32* unit = nullptr) const;  // (its own, or of what it stands for)
    std::string string(const Entry& e, u32 name) const;
    std::string spell(u64 type, std::string inner, u32 deep) const;
    u64 bytes_of_type(u64 type, u32 deep) const;
    u64 align_of_type(u64 type, u32 deep) const;
    u64 past(const Entry& e) const;  // the entry after it and all it holds
    u32 unit_of(u64 entry) const;  // (by where it is)
    const DebugType* named(u64 entry) const;
    std::string function_name(u64 entry) const;
    std::vector<DebugLocal::Place> places(const Entry& e, u32 attribute) const;

    std::shared_ptr<const BinFile> file_;
    dwarf::Reader r_;
    std::vector<std::unique_ptr<std::string>> held_;  // (sections the linker's numbers were written in)
    std::shared_ptr<const DebugJoin> join_;           // (its .dwo files' with its own; null: none)
    bool alone_ = false;                              // (it is a .dwo)
    std::vector<u64> base_;                           // (each section's address here)
    bool laid_ = false;                               // (they are not the file's own)
    std::vector<dwarf::Head> heads_;                  // (the units', as units_)
    std::vector<DebugUnit> units_;
    std::vector<DebugSection> sections_;
    std::vector<DebugType> types_;
    std::vector<std::pair<u64, u32>> type_entries_;   // (each type's entry, in order, and which of types_ it is)
    std::unordered_map<u64, u64> signatures_;         // (a type unit's number to its type's entry)
    std::vector<DebugVariable> variables_;
    std::vector<DebugFunction> functions_;
    struct Span {
        u64 lo, hi;
        u32 unit;
    };
    std::vector<Span> spans_;  // (addresses to units, in order, none over another)
    std::array<u64, kDebugParts> shared_{}, nobody_{};
    mutable std::unordered_map<u32, std::vector<std::string>> files_;
};

// Where a program's debug information may be apart from it, in the order to
// look: a Mac's .dSYM, a .debug file, the system's by its build id. One is
// its own if its id is the same.
std::vector<std::string> debug_files_of(const std::string& path, const BinFile& f);

// A call frame section's descriptions (.eh_frame, .debug_frame), each with
// the address of the code it is of (~0: shared by several).
struct FrameSpan {
    u64 at = 0, size = 0, addr = ~0ull;
};
std::vector<FrameSpan> frame_spans(std::string_view bytes, u64 addr, bool eh, bool little, u32 address_size);

}  // namespace blit
