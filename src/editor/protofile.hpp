#pragma once
// A .proto file read (Protocol Buffers' own language: proto2, proto3 and
// the editions), and those it imports: its messages, their fields and
// enums, by their full names. What a binary message needs to be read by
// it, not a compiler's checks: options, services and reserved numbers are
// passed over.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ProtoField {
    enum Type : u8 { kDouble, kFloat, kInt32, kInt64, kUint32, kUint64, kSint32, kSint64, kFixed32, kFixed64, kSfixed32, kSfixed64, kBool, kString, kBytes, kNamed } type = kNamed;
    bool repeated = false, map = false;
    u32 number = 0, line = 0;
    std::string name;
    std::string of;               // kNamed: the message or enum, as written, then its full name ("" once: there is none)
    Type key = kString;           // a map's
    u32 file = 0;                 // of ProtoFile::files (an extension may be in another than its message)
};

struct ProtoMessage {
    std::string name;             // in full: "pkg.Outer.Inner"
    std::vector<ProtoField> fields;
    u32 file = 0, line = 0;
    const ProtoField* find(u32 number) const;
};

struct ProtoEnum {
    std::string name;
    std::map<i64, std::string> values;
};

struct ProtoFile {
    std::vector<std::string> files;              // those read, the one asked for first
    std::vector<std::string> own;                // its own messages, in the order they are written
    std::map<std::string, ProtoMessage, std::less<>> messages;
    std::map<std::string, ProtoEnum, std::less<>> enums;
    const ProtoMessage* message(std::string_view name) const;
};

// The .proto at `path` and its imports (each looked for in `roots`, the
// file's own folder, and those above it; Google's own well-known types are
// built in). False, and why, where it can't be read ("x.proto:3: ...").
bool proto_file(const std::string& path, const std::vector<std::string>& roots, const std::function<bool(const std::string& path, std::string* text)>& read, ProtoFile* out, std::string* why);

const char* proto_type_name(ProtoField::Type t);  // "sint32"

}  // namespace blit
