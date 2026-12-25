#pragma once
// What deflate packed, unpacked in memory: zlib's streams, gzip's files and
// a zip's members. Always to at most so many bytes, whatever the packed
// ones say of their size, and with room made only as it is needed: a file
// that lies about it, or a "bomb", costs no more than that.
#include <stop_token>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// What is around the deflated bytes.
enum class Packed : u8 {
    kZlib,        // zlib's header and sum
    kGzip,        // gzip's members, one after another: all of them, as one file (what follows them, padding, is left)
    kGzipMember,  // the first of them alone
    kRaw,         // nothing: a zip's member
    kAny,         // zlib's or gzip's, as its first bytes say
};

enum class Unpacked : u8 {
    kWhole,
    kShort,    // it ended before its end
    kDamaged,  // not such a stream, or its sum is another
    kLarge,    // more than was allowed
    kStopped,
};

// `in` unpacked onto the end of *out: `most` bytes at most. What came
// before it went wrong is on *out too, for a reader that can use a part of
// it. `used`: how many of `in`'s bytes it took.
Unpacked inflate_to(std::string_view in, Packed how, u64 most, std::string* out, std::stop_token stop = {}, u64* used = nullptr);
// The same as why it failed: "cut short", "damaged", "larger than blit
// unpacks", "Stopped" ("" for kWhole).
const char* unpacked_why(Unpacked u);

// `in` unpacked into exactly `size` bytes, as what holds it says they are.
// False, and *out empty, if they are not that many.
bool inflate_exact(std::string_view in, Packed how, u64 size, std::string* out);
bool inflate_exact(std::string_view in, Packed how, char* out, size_t size);  // (into room there already)

// Whether bytes start as a gzipped file does.
inline bool is_gzip(std::string_view bytes) { return bytes.size() > 2 && bytes[0] == '\x1f' && bytes[1] == '\x8b'; }

// A gzipped file unpacked onto the end of *out. False, and why: it is
// damaged, or it unpacks to more than `most` bytes.
bool gunzip(std::string_view in, std::string* out, u64 most, std::string* why, std::stop_token stop = {});

}  // namespace blit
