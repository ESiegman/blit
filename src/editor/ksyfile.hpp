#pragma once
// A Kaitai Struct description (.ksy: https://doc.kaitai.io) read into the
// types it lays over a file, its expressions parsed. ksyread.cpp reads a
// file by it. A .ksy is YAML (yaml.hpp).
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// An expression: a tree of what is worked out.
struct KsExpr {
    enum Op : u8 {
        kInt, kFloat, kText, kBool, kArray,  // as they are written
        kName,                               // a field, an instance, a parameter, _io, _parent, ...
        kEnum,                               // name: "type::enum", text: the value's
        kMember, kCall, kIndex, kCast,       // a.name, a.name(args), a[b], a.as<name>
        kSizeOf, kBitSizeOf,                 // sizeof<name>
        kNot, kMinus, kInvert,
        kMul, kDiv, kMod, kAdd, kSub, kShl, kShr, kAnd, kXor, kOr, kLess, kLessEq, kMore, kMoreEq, kEq, kNotEq, kBoth, kEither,
        kPick,  // a ? b : c
        kJoin,  // f"...": its parts as one text
    } op = kInt;
    i64 number = 0;
    bool past = false;  // (a whole number past an i64)
    double real = 0;
    std::string name, text;
    std::vector<KsExpr> args;
};
// False, and why, where it is none.
bool ks_expr(std::string_view text, KsExpr* out, std::string* why);

struct KsType;
struct KsFile;

// What a field is read as: one of the built-in types, or one of the .ksy's.
struct KsTypeRef {
    enum Kind : u8 { kBytes, kUnsigned, kSigned, kFloat, kBits, kStr, kStrz, kUser } kind = kBytes;
    u8 size = 0;          // the whole numbers' and floats' bytes, kBits' bits
    enum Order : u8 { kOwn, kLittle, kBig } order = kOwn;  // kOwn: its type's
    std::string name;     // as written ("u4le", "chunk", "a::b")
    std::vector<KsExpr> args;
};

struct KsProcess {
    enum Kind : u8 { kNone, kXor, kRotateLeft, kRotateRight, kZlib, kOther } kind = kNone;
    std::string name;
    std::vector<KsExpr> args;
};

// A field: of `seq`, or an instance.
struct KsAttr {
    std::string id;
    KsTypeRef type;
    // The type chosen by a value (`switch-on`): each case, and what none of them is read as.
    std::unique_ptr<KsExpr> on;
    std::vector<std::pair<KsExpr, KsTypeRef>> cases;
    std::unique_ptr<KsTypeRef> otherwise;
    std::unique_ptr<KsExpr> size, only_if, times, until, pos, io, value, parent;
    bool parent_none = false;                    // (parent: false)
    enum Repeat : u8 { kOnce, kToEnd, kTimes, kUntil } repeat = kOnce;
    bool size_eos = false, has_contents = false, consume = true, include = false, eos_error = true;
    std::string contents, terminator, enumeration, encoding, doc;
    bool has_terminator = false;
    int pad_right = -1;
    KsProcess process;
    std::unique_ptr<KsExpr> least, most, valid;  // `valid`'s min and max, and its expr
    std::vector<KsExpr> any_of;                  // and what it may be (one: what it must be)
    bool in_enum = false;                        // and that its enum has it
    u32 line = 0;                                // in the file, from 1 (0: not found)
};

struct KsType {
    std::string id;
    const KsFile* file = nullptr;
    const KsType* outer = nullptr;
    std::vector<KsAttr> seq, instances;
    std::vector<std::pair<std::string, KsTypeRef>> params;
    std::map<std::string, std::unique_ptr<KsType>, std::less<>> types;
    std::map<std::string, std::map<i64, std::string>, std::less<>> enums;
    std::string encoding;
    enum Order : u8 { kNotSaid, kLittle, kBig, kPicked } order = kNotSaid;
    std::unique_ptr<KsExpr> order_on;            // kPicked: little by a value
    std::vector<std::pair<KsExpr, bool>> order_cases;  // (true: big)
    int order_otherwise = -1;                    // 0 little, 1 big, -1 it is a mistake
    bool bits_little = false;
    std::unique_ptr<KsExpr> words;               // `to-string`
    u32 line = 0;
};

struct KsFile {
    std::string path, title;
    std::vector<std::string> endings;            // `file-extension`
    std::vector<std::string> imports;
    KsType root;
    std::vector<std::string> files;              // it and its imports, by KsFile::number
    u32 number = 0;
    // The types it imports, by their names (each a file's root).
    std::map<std::string, std::unique_ptr<KsFile>, std::less<>> imported;  // (the first file's only: all of them)
};

// The .ksy at `path` with its imports (each looked for beside the file that
// imports it; one that starts with a /, in `roots` and the folders above).
// Null, and why, where it can't be read ("x.ksy: chunk.len: ...").
std::shared_ptr<const KsFile> ks_file(const std::string& path, const std::vector<std::string>& roots, const std::function<bool(const std::string& path, std::string* text)>& read, std::string* why);
// Its title and its files' endings, for a list to choose from (false: it is no .ksy).
bool ks_about(std::string_view text, std::string* title, std::vector<std::string>* endings);

}  // namespace blit
