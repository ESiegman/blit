#pragma once
// A crash dump a board's firmware saved in its flash: what the first bytes
// of the place kept for one say (is there one, how long it is, is it one
// blit reads), so that no more of the flash is read than there is to read,
// and which dump it is, so that one read before is known again.
//
// A way firmware lays a dump out in flash is a row of flash_dump_kinds():
// ESP-IDF's core dump partition (components/espcoredump) and Zephyr's flash
// backend (subsys/debug/coredump/coredump_backend_flash_partition.c). What
// is read of one is a dump of dumpimage.hpp's: its reader is a row of
// dump_formats(). Pure: bytes in, words out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// How much of the place's start is read to tell.
inline constexpr u32 kFlashDumpHead = 1024;
// And how much says whether there is one, and most often which: a look that
// is not to take long.
inline constexpr u32 kFlashDumpGlance = 256;

struct FlashDumpHead {
    std::string_view kind;  // the row's name ("" none knows it)
    bool there = false;     // a dump is there, and `size` bytes from the start hold it whole
    u64 size = 0;
    // The bytes that tell it from any other: its checksum, or its start.
    u64 mark_at = 0;
    u32 mark_size = 0;
    std::string why;  // (not there) why not: "" the place is empty
};

struct FlashDumpKind {
    std::string_view name;
    // Whether the bytes begin as its header does, and what it says.
    bool (*look)(std::string_view head, u64 room, FlashDumpHead* out);
};
const std::vector<FlashDumpKind>& flash_dump_kinds();

// What is at the start of a place of `room` bytes, from its first bytes (kFlashDumpHead of them).
FlashDumpHead flash_dump_look(std::string_view head, u64 room);
// A name for the dump, the same each time it is read, from the bytes of its mark.
std::string flash_dump_id(const FlashDumpHead& h, std::string_view mark);

// What a board says of one as it starts, or once it has crashed, in its log.
struct FlashDumpSaid {
    enum What : u8 {
        kNothing,
        kSaved,  // it has just been written
        kFound,  // it is there (from now, or from long ago)
    } what = kNothing;
    u64 size = 0;  // (0: it does not say)
};
FlashDumpSaid flash_dump_said(std::string_view line);

}  // namespace blit
