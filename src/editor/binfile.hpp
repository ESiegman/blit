#pragma once
// A program, library, object file, archive, firmware image or linker map
// read into one model, whatever its format: its sections and segments, its
// symbols and the object or library each is from or needs, the libraries it
// loads, the files it is made of. The binary inspector (bininspect.hpp)
// shows it, and knows no format.
//
// A format is a row of bin_formats(): how its files are told, and a reader
// that fills in a BinFile (binelf.cpp, binmacho.cpp, binarchive.cpp,
// binimage.cpp). Pure: bytes in, the model out; no window, and nothing of
// the disk but what `BinSource` gives.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"
#include "rawdisasm.hpp"

namespace blit {

class Elf;
struct FwImage;
struct SizeTree;

struct BinSection {
    enum Use : u8 { kOther, kCode, kData, kReadOnly, kZeroed, kDebug };
    std::string name;   // ".text", "__TEXT,__text"
    std::string tool;   // the name an objdump's -j has it by, where that is another
    std::string type;   // as its format calls it ("PROGBITS", "zerofill")
    std::string flags;  // how it is loaded, "RWX"'s letters; "" not loaded
    u64 addr = 0, offset = 0, size = 0;  // (offset: in the file)
    Use use = kOther;
    bool loaded = false;     // it takes room in memory
    std::string_view bytes;  // what it holds, unpacked ("" none in the file)
    u32 part = ~0u;          // an archive's: the member it is in (BinFile::parts)
    // How random its bytes are, in bits a byte (0 all the same, 8 packed or
    // encrypted), and the same of each of its equal blocks, for the strip
    // (0 to 255: 0 to 8 bits).
    float entropy = 0;
    std::vector<u8> heat;
};

struct BinSegment {
    std::string name;  // "LOAD", "__TEXT"
    std::string flags;
    u64 addr = 0, stored = 0;  // where it runs; where it is stored (another address where the two differ)
    u64 file_size = 0, size = 0;
    std::string_view bytes;  // what the file has of it
};

struct BinSymbol {
    enum Kind : u8 { kLabel, kFunction, kObject };
    enum Bind : u8 { kLocal, kGlobal, kWeak };
    std::string_view name;
    u64 addr = 0, size = 0;
    u32 section = ~0u;  // (~0u: none, a symbol needed or absolute)
    Kind kind = kLabel;
    Bind bind = kGlobal;
    bool needed = false;    // not defined here: something else gives it
    bool exported = false;  // others can use it once this is loaded
    u32 from = 0;           // BinFile::places: the object it was made from; one needed, what gives it
    u32 source = 0;         // BinFile::places: its source file, where the file says
};

struct BinLibrary {
    std::string name;  // as the file names it
    std::string path;  // where it was found here ("": not looked for, or not found)
    std::string note;  // "weak", "re-exported"
};

// A file in this one: an archive's member, a universal file's program for
// one processor.
struct BinPart {
    std::string name, what;  // (what: "ARM object")
    u64 offset = 0, size = 0;
    bool opens = false;  // blit reads it (bin_part)
};

// A run of the file that is no section's: its headers, its tables of symbols.
struct BinExtent {
    std::string name;
    u64 offset = 0, size = 0;
    u32 part = ~0u;  // (an archive's: the member it is in)
};

// What the linker would yet write in an object file's section, so that what
// it says of other places can be read before then: a number at `at`, made
// `value`, or that added to it or taken from it.
struct BinFix {
    enum How : u8 { kSet, kAdd, kSub } how = kSet;
    u8 bytes = 4;      // (0: a LEB128, kept as long as it is)
    u32 section = 0;   // whose bytes
    u32 target = ~0u;  // the section `value` is counted from (~0u: none, it is the address)
    u64 at = 0, value = 0;
};

// What an object file's code or data says of another place, for its linker to
// write in: a call's function, a table's entry.
struct BinRef {
    enum How : u8 {
        kSet, kAdd, kSub,  // a number worked out from places: as BinFix
        kAddress,          // the address of it
        kNear,             // how far it is from here
        kCode,             // as an instruction has it
    } how = kCode;
    u8 bytes = 4;       // (0: a LEB128)
    bool inside = false;  // the instruction has more to add to `value`
    u32 section = 0;    // whose bytes
    u32 target = ~0u;   // the section it refers to (~0u: none of this file)
    u64 at = 0;         // where, as that section's addresses are
    u64 value = 0;      // the address there
    std::string_view name;  // the symbol's ("": a section's)
};

// A place in a linked program that its loader writes, or that leads to one
// (an import's stub): what is there once it runs, which its bytes do not say
// or say in the loader's own way.
struct BinSlot {
    u64 at = 0;             // where, in memory
    std::string_view name;  // the symbol it is for ("": an address in this file)
    u64 to = 0;             // that address; with a name, what is added to the symbol's
};

struct BinFile {
    std::string format;   // "ELF", "Mach-O", "archive", "Intel HEX", "GNU ld map"
    std::string machine;  // "x86-64" ("" not known)
    std::string kind;     // "executable", "shared library", "object"
    std::vector<std::string> facts;  // its header in words
    std::vector<std::pair<std::string, std::string>> notes;  // named facts, a line each ("build id", "3f2a...")
    bool ranges = false;             // its sections are but the runs of bytes it has: named by their order, or alike
    u64 entry = 0;
    bool has_entry = false;
    bool holds = false;  // it is there for the files in it: a filesystem, a disk's image, a packed file (bincontents.cpp opens it)
    std::vector<BinSegment> segments;
    std::vector<BinSection> sections;
    std::vector<BinSymbol> symbols;       // defined ones by address, then those needed
    std::vector<std::string> shown;       // each symbol's name as a person writes it ("": as it is)
    std::vector<std::string> places{""};  // what a symbol's `from` and `source` name (0: not known)
    std::vector<BinLibrary> needs;
    std::vector<std::string> search;      // folders it has its libraries looked for in, as it says them
    std::vector<BinPart> parts;
    std::vector<BinExtent> extents;       // ({}: its sections are not where its offsets say, as in an Intel HEX)
    std::string id;                       // what a build of it alone has: a build id, a uuid ("": none)
    std::function<std::vector<BinFix>()> fixes;  // an object file's, for its debug information (null: none)
    std::function<std::vector<BinRef>()> refs;   // an object file's or an archive's, of its code and data (null: none)
    std::function<std::vector<BinSlot>()> slots;  // a linked program's (null: none)
    char prefix = 0;                      // what C's names have before them in it (0: nothing)
    CodeKind code;                      // its processor, to disassemble it (not known(): asked for)
    std::vector<std::string> objdumps;  // the programs that read this format, in order ({}: none does, its bytes are given to one)
    std::shared_ptr<const std::string> bytes;  // the file's
    std::shared_ptr<const Elf> elf;            // an ELF's (its debug information: addrsrc.hpp)
    std::shared_ptr<const SizeTree> tree;      // a linker map's own sizes
    std::shared_ptr<const void> held;          // (what the views point into, beside `bytes`)

    u32 place(std::string name);                       // `places`'s number for it, added if it is new
    const BinSymbol* symbol_at(u64 addr) const;        // the defined one an address is in (null: none)
    std::string_view name_of(size_t symbol) const { return shown[symbol].empty() ? symbols[symbol].name : std::string_view(shown[symbol]); }
    u64 loaded() const;                                // bytes its loaded sections take in memory

private:
    std::unordered_map<std::string, u32> place_index_;
};

// What a section is called among the file's ("main.o .text": an archive's).
std::string bin_section_name(const BinFile& f, const BinSection& s);

// What a reader may ask of the disk: a file's whole bytes (false: not
// there). Null: nothing is asked (a file on another machine, a test).
using BinSource = std::function<bool(const std::string& path, std::string* bytes)>;

struct BinInput {
    std::string path, name;  // (path: "" for a part of another file)
    std::shared_ptr<const std::string> bytes;
    BinSource disk;
    bool any = false;  // one of no format blit reads is still read, as its bytes alone (a file someone chose)
};

struct BinFormat {
    const char* name;
    // Whether a file is one, by its name and its first 64 bytes or more.
    bool (*is)(std::string_view name, std::string_view head);
    // Its bytes read; false, and why, when they are not one.
    bool (*read)(const BinInput& in, BinFile* out, std::string* why);
    // A file of it chosen in the tree opens in the inspector (else as text,
    // and the inspector's commands take it: a linker map).
    bool opens = true;
};
// Every format, in the order they are asked (a new one is a row here).
const std::vector<BinFormat>& bin_formats();
// The one a file is (null: none).
const BinFormat* bin_format(std::string_view name, std::string_view head);

// A file read by its format, its symbols in order and its sections'
// entropy worked out; null, and why, when it is none or damaged.
std::shared_ptr<const BinFile> bin_read(BinInput in, std::string* why);
// A part of it read the same way.
std::shared_ptr<const BinFile> bin_part(const BinFile& f, size_t part, std::string* why);
// Bytes blit has as addresses (a flash read back) as a file of its own.
std::shared_ptr<const BinFile> bin_of_image(FwImage img);
// What it puts in memory, by address, as a flasher writes it.
FwImage bin_image(const BinFile& f);

// Its bytes as they are in the device: the file whole, where it holds them
// as they are; one that writes them as text or in blocks (Intel HEX,
// S-records, UF2), or that is no file, its ranges.
struct BinPiece {
    std::string name;  // ("": the file)
    u64 addr = 0;
    std::string_view bytes;
};
std::vector<BinPiece> bin_pieces(const BinFile& f);

// The object each symbol is from as a linker map says it, and its source
// file as the debug information does ("" not said): what `symbols` has for
// those whose own format does not say. By the symbols' numbers.
std::vector<std::string> bin_map_objects(const BinFile& f, const SizeTree& map);

// Shannon's entropy, in bits a byte.
float bin_entropy(std::string_view bytes);
// That of each of `blocks` equal parts (0 to 255: 0 to 8 bits a byte).
std::vector<u8> bin_heat(std::string_view bytes, size_t blocks);

// A file's integers, read within its bytes: 0, and `ok` false from then on,
// past the end. (The readers'.)
struct BinBytes {
    std::string_view b;
    bool little = true;
    bool ok = true;
    u64 at(u64 off, u32 n);
    std::string_view text(u64 off, u64 most = ~0ull) const;  // up to its NUL
    std::string_view cut(u64 off, u64 n) const;              // ("" past the end)
};

bool elf_is(std::string_view name, std::string_view head);
bool elf_read(const BinInput& in, BinFile* out, std::string* why);
bool macho_is(std::string_view name, std::string_view head);
bool macho_read(const BinInput& in, BinFile* out, std::string* why);
bool universal_is(std::string_view name, std::string_view head);
bool universal_read(const BinInput& in, BinFile* out, std::string* why);
bool ar_is(std::string_view name, std::string_view head);
bool ar_read(const BinInput& in, BinFile* out, std::string* why);
bool image_is(std::string_view name, std::string_view head);
bool image_read(const BinInput& in, BinFile* out, std::string* why);
bool nested_is(std::string_view name, std::string_view head);  // (filesystems, disks, boot images)
bool packed_is(std::string_view name, std::string_view head);  // (zip, tar, gzip and the rest)
bool nested_read(const BinInput& in, BinFile* out, std::string* why);
bool map_is(std::string_view name, std::string_view head);
bool map_read(const BinInput& in, BinFile* out, std::string* why);

}  // namespace blit
