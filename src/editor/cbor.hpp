#pragma once
// CBOR (RFC 8949), as much of it as devices speak: whole numbers, byte and
// text strings, arrays, maps, true, false and null, each of a length said
// first or ended by a break (zcbor writes the first, TinyCBOR the second).
// Floats and tags are read and passed over. What is read may be anything:
// it is bounded by the bytes there are, and by how deep it nests.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Cbor {
    enum Kind : u8 { kNone, kInt, kBytes, kText, kArray, kMap, kBool, kNull, kOther } kind = kNone;
    i64 number = 0;     // kInt (one past an i64: the nearest there is), kBool
    std::string text;   // kBytes, kText
    std::vector<Cbor> items;         // kArray; kMap: the values with a text key
    std::vector<std::string> keys;   // kMap: theirs, in the same order

    const Cbor* find(std::string_view key) const;  // a map's (null: none of that name)
    i64 num(std::string_view key, i64 otherwise = 0) const;
    bool yes(std::string_view key) const;          // a map's true
    std::string str(std::string_view key) const;   // a map's text or bytes, "" if none
};

// The first value of `in`, taken off it; false (nothing taken) when it is
// cut short or is not CBOR.
bool cbor_read(std::string_view* in, Cbor* out);

// Written, a piece at a time: a map of n members is cbor_map(n), then each
// one's key (cbor_text) and value.
void cbor_int(std::string& out, i64 v);
void cbor_text(std::string& out, std::string_view s);
void cbor_bytes(std::string& out, std::string_view s);
void cbor_bool(std::string& out, bool v);
void cbor_map(std::string& out, size_t members);

}  // namespace blit
