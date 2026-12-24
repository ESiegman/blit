#pragma once
// MATLAB functions read by their signature and `arguments` blocks, and what a call may be given next.
//
//   function out = resize(im, scale, opts)
//       % RESIZE  Scale a picture.
//       arguments
//           im (:,:) double
//           scale (1,1) double {mustBePositive} = 2   % how much larger
//           opts.Mode (1,1) string {mustBeMember(opts.Mode, ["fast", "good"])} = "fast"
//       end
//
// Read without MATLAB: a project's files, by where they are (a +package's,
// an @class's, a class's methods, a private folder's), the function a call
// at the cursor is of, which of its arguments is being typed, and the names
// and values that may go there. All of it is pure: text in, data out.
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// Where a line's code ends: at its comment, at a "..." that carries it on,
// or at its end. (A ' after a name or a bracket transposes; any other opens
// a text.)
size_t matlab_code_end(std::string_view line);

struct MlParam {
    std::string name, group;      // "Mode" of "opts.Mode" ("" for one given by its place)
    std::string size, type;       // "(1,1)", "double"
    std::string checks, preset;   // "{mustBePositive}", its default
    std::string note;             // its comment
    std::vector<std::string> values;  // what mustBeMember (or its type) lets it be
    bool quoted = false;          // (those are texts)
    bool optional = false, repeating = false;
    bool named() const { return !group.empty(); }
};

struct MlFunction {
    std::string name, help;            // its first comment line, without its own name
    std::vector<std::string> outputs;
    std::vector<MlParam> params;
    std::vector<std::string> props_of;  // classes whose properties are names too (opts.?Class)
    bool block = false;                // it has an arguments block
    bool method = false, fixed = false;  // (a class's; one that takes no object: Static)
};

struct MlFile {
    std::string cls;                   // its classdef's name ("" for none)
    std::vector<std::string> supers, enums;
    std::vector<MlParam> props;        // the properties anyone may set
    std::vector<MlFunction> functions;
    std::vector<std::string> imports;  // "pkg.*", "pkg.fn"
};
MlFile matlab_outline(std::string_view text);

// A project's files by the names a call has for them.
struct MlEntry {
    std::string path, folder;  // folder: the one its packages and class are in
    std::string pkg;           // "a.b" for +a/+b
    std::string cls;           // the @class folder it is in
    std::string stem;          // its own name
    std::string inside;        // a private folder's: the folder whose files see it
    std::shared_ptr<const MlFile> file;
    std::string name() const;  // "a.b.fn", "a.b.Class.method"
};
MlEntry matlab_entry(std::string_view path);  // (its file not read)

class MlProject {
public:
    void add(MlEntry e);
    void remove(const std::string& path);
    const MlEntry* at(const std::string& path) const;
    std::vector<const MlEntry*> named(const std::string& name) const;
    size_t size() const { return by_path_.size(); }

private:
    std::map<std::string, std::shared_ptr<const MlEntry>> by_path_;
    std::multimap<std::string, std::shared_ptr<const MlEntry>> by_name_;
};

struct MlArg {
    u64 from = 0, to = 0;  // bytes of the text (spaces around it left out)
    std::string text;
};
// The call a place in a text is in.
struct MlCall {
    std::string name;        // as written: "resize", "pkg.fn", "obj.area"
    u64 at = 0;              // where it is
    std::vector<MlArg> args;  // every one written, those after the place too (to the line's end)
    size_t arg = 0;          // the one the place is in
    bool nested = false;     // (in brackets of that argument)
};
std::optional<MlCall> matlab_call(std::string_view text, u64 at);
// The name at a place, as a call without arguments ("pkg.fn" whole).
std::optional<MlCall> matlab_name_at(std::string_view text, u64 at);

struct MlFound {
    const MlFunction* fn = nullptr;
    std::shared_ptr<const MlFile> keep;  // (what fn is in)
    std::string path, pkg;               // where it is
    bool bound = false;                  // called on an object: its first argument is that
    explicit operator bool() const { return fn != nullptr; }
};
// The function a call is of. `path` is the text's file, `front` it read as
// it is now. None for a name that is a variable there.
MlFound matlab_find(const MlProject& all, const std::string& path, const std::shared_ptr<const MlFile>& front, std::string_view text, const MlCall& call);
// With the names its opts.?Class stands for and the members of its
// arguments' enumerations written out.
MlFunction matlab_whole(const MlProject& all, const MlFound& f);

struct MlHint {
    std::string label;         // "out = resize(im, [scale], Mode=)"
    u32 from = 0, to = 0;      // the argument typed, in it (both 0: none)
    std::vector<std::string> about;  // that argument, and the function's help
};
MlHint matlab_hint(const MlFunction& fn, bool bound, const MlCall& call);
// The whole of it: each argument on a line.
std::vector<std::string> matlab_describe(const MlFunction& fn, bool bound);

struct MlOffer {
    std::string label, insert, detail;
    bool value = false;  // (a value; else an argument's name)
};
// What may be typed at a place in a call: an argument's values, or the
// names not given yet. Unless asked for, names only once one has been
// begun or nothing else can go there. *from: where what is typed of it
// starts; *tail: how much after the place goes with it.
std::vector<MlOffer> matlab_offers(const MlFunction& fn, bool bound, const MlCall& call, std::string_view text, u64 at, bool asked, u64* from, u32* tail);

}  // namespace blit
