#pragma once
// The hardware layer of a board's program, as its headers declare it: the
// functions the application's logic calls, each with how its arguments and
// what it gives are carried between two machines whose ints, pointers and
// structs are not alike. Read from the text a C preprocessor gives (so
// macros and #if are its to work out), checked, written as the two C files
// that carry the calls (over src/editor/hostlogic/, which has the rest of
// both sides), and as a line of text for each function, by which a
// recording's bytes are read again (HwValue).
//
// What cannot be carried is left out and said, never guessed at: a callback,
// a variable number of arguments, a pointer to bytes with no length told.
// Nothing here runs anything or knows an architecture.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HwField;
struct HwType {
    enum Kind : u8 { kVoid, kBool, kChar, kU8, kI8, kU16, kI16, kU32, kI32, kU64, kI64, kF32, kF64, kEnum, kHandle, kText, kStruct };
    Kind kind = kVoid;
    std::string spelled;                             // in C ("uint8_t", "struct sample")
    std::vector<std::pair<std::string, i64>> names;  // an enum's
    std::vector<HwField> fields;                     // a struct's
    bool operator==(const HwType&) const;
    // One byte each, sent as they are.
    bool bytes() const { return kind == kChar || kind == kU8 || kind == kI8; }
    bool is_signed() const { return kind == kI8 || kind == kI16 || kind == kI32 || kind == kI64 || kind == kEnum; }
};
struct HwField {
    std::string name;
    HwType type;
    u32 count = 0;  // an array's elements (0: it is none)
    bool operator==(const HwField&) const = default;
};
struct HwParam {
    enum Way : u8 { kValue, kIn, kOut, kInOut };  // (the last three: given by its address)
    std::string name;
    HwType type;        // (of one, where it is given by its address)
    Way way = kValue;
    bool many = false;  // several, not one
    std::string count;  // how many, in C ("length", "2 * n", "6")
    std::string declared;  // as the function's definition has it, with a name
    bool operator==(const HwParam&) const;  // (as they are carried)
};
struct HwFunction {
    std::string name;
    HwType returns;
    std::vector<HwParam> params;
    std::string returns_declared;  // "const char*"
    std::string file;              // where it is declared
    u32 line = 0;                  // (from 1)
    std::string why;               // why it cannot be carried ("" it can)
    // "i2c_read(address:u8,buffer:out u8[],length:u32)->i32": how it is carried, whole.
    std::string text() const;
};
struct HwLayer {
    std::vector<HwFunction> calls;     // in the order of the headers
    std::vector<HwFunction> left_out;  // each with why
    u32 number() const;                // the same for two layers whose calls are carried alike
};

// What the project says of a function: "here" (the logic has its own), or by
// a parameter's name how it is carried: "out", "in[2 * n]", "inout[length]", "handle".
struct HwSaid {
    bool here = false;
    std::map<std::string, std::string> params;
};

// The functions declared in `headers` (paths as the preprocessor's line
// markers have them, or their ends), read from its output. `defined`: names
// the logic's own sources define, which are its own.
HwLayer hw_layer(std::string_view preprocessed, const std::vector<std::string>& headers, const std::map<std::string, HwSaid>& said = {});

// The two C files: `include` the headers as they are to be included.
std::string hw_host_source(const HwLayer& l, const std::vector<std::string>& include, const std::string& folder);
std::string hw_board_source(const HwLayer& l, const std::vector<std::string>& include);

// ---------------------------------------------------------------- the bytes of a call

// HwFunction::text() read again (false: it is not one).
bool hw_function_read(std::string_view text, HwFunction* out);
// A call's arguments, and what it gave, as they are read by a person:
// "address: 0x48, length: 2" and "0, buffer: 1a 80". Bytes that are not
// what the function says: as hex, with a "?" before them.
std::string hw_asked_text(const HwFunction& f, std::string_view asked);
std::string hw_told_text(const HwFunction& f, std::string_view asked, std::string_view told);

// The bytes' numbers (blit_wire.h's).
void hw_put_u(std::string* out, u64 v);
bool hw_get_u(std::string_view in, size_t* at, u64* v);

// How much a header looks like a hardware layer's by its name, for a list to
// choose from: 0 for the likeliest (hal), more for the others (bsp, driver,
// ..., board), the most for one with no such word.
size_t hw_header_rank(std::string_view path);

}  // namespace blit
