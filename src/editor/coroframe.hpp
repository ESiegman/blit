#pragma once
// What a C++ coroutine keeps in its frame, and why: each piece of it with
// its place and size, as the compiler's debug information has the frame
// (GCC's and clang's own types for it, a row of kFrames in coroframe.cpp
// each), and the reason as the source gives it: which co_await a variable
// has to outlive, and where it is used after.
#include <string>
#include <string_view>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"
#include "objcode.hpp"
#include "syntaxtree.hpp"

namespace blit {

class DebugInfo;

// A coroutine's body in the source, by its tokens (SourceCode's).
struct CoroBody {
    struct Suspend {
        u32 token = 0, line = 0;
        bool yields = false;
        std::string text;  // what it waits on, "read(path)", cut short
    };
    struct Loop {
        u32 from = 0, to = 0, line = 0;  // (from its for, while or do to its end)
    };
    u32 params = SourceCode::kNone;  // the ( before them (kNone: a lambda with none)
    u32 open = 0, close = 0;         // its braces
    u32 first_line = 0, last_line = 0;  // from its parameters to its last brace
    std::vector<Suspend> suspends;
    std::vector<Loop> loops;
};
// Every coroutine in a source file, in order. A lambda's own is apart from
// the function it is in.
std::vector<CoroBody> coro_bodies(const SourceCode& source);

// Why a variable is in the frame, as the source has it. `nth`: which of
// those with the name, in the order of the blocks they are in.
struct CoroWhy {
    std::string why;
    u32 line = 0;        // where it is declared
    bool needed = true;  // (false: nothing after a suspension names it)
};
CoroWhy coro_why(const SourceCode& source, const CoroBody& body, std::string_view name, u32 nth = 0);

struct CoroItem {
    enum Kind : u8 { kRuntime, kPromise, kParameter, kVariable, kAwaiter, kTemporary, kPadding } kind = kVariable;
    u64 at = 0, size = 0;
    std::string name, type, why;
    u32 line = 0;
    bool needed = true;
};
const char* coro_kind(CoroItem::Kind k);  // "promise", "variable"

struct CoroFrame {
    std::string name;  // the coroutine's, demangled
    std::string path;  // its source's
    u32 line = 0;      // its first and last lines (0: not known)
    u32 last_line = 0;
    u64 size = 0;      // what it asks for memory for
    bool asked = false;  // that is read from its code (else: from the debug information alone)
    u32 suspends = 0;
    std::vector<CoroItem> items;  // by place
};

// `source` is the text of the file `path`; the coroutines of others have no
// reasons from theirs.
std::vector<CoroFrame> coro_frames(const BinFile& f, const DebugInfo& info, const ObjectCode& code, std::string_view source, std::string_view path);

}  // namespace blit
