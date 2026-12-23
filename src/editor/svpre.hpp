#pragma once
// A Verilog source as a compiler sees it once its directives are done: its
// macros written out, one arm of each `ifdef left, its `include files put
// in. Every line keeps the place it came from. For what must read, or
// write again, exactly what a simulator compiles (simprobe.hpp); the readers
// of a design's hierarchy and logic do with less (hdltokens.hpp).
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SvMacro {
    bool takes = false;  // (it has arguments, if none: `M())
    std::vector<std::pair<std::string, std::string>> args;  // each one's name, and its default ("\x01": none)
    std::string body;
};
using SvMacros = std::map<std::string, SvMacro, std::less<>>;

struct SvPreIo {
    // A file's text (false: it cannot be read).
    std::function<bool(const std::string& path, std::string* text)> read;
    std::vector<std::string> incdirs;
};

struct SvPre {
    std::string text;
    std::vector<std::string> files;  // the source, then those it includes
    struct Place {
        u32 file = 0, line = 0;  // (from 1)
    };
    std::vector<Place> lines;  // of each line of `text`
};

// `macros`: those defined so far (the command line's, the files' before
// this one), and those this one defines after. False, and why: an `include that cannot
// be found, a macro not defined, an `ifdef with no `endif.
// The directives that say how what follows is compiled (`timescale,
// `default_nettype) stay in the text, and so do the `defines, for a library file
// that uses one.
bool sv_preprocess(const std::string& path, std::string_view text, const SvPreIo& io, SvMacros* macros, SvPre* out, std::string* why);

// "NAME=value", as a command line defines one.
void sv_define(std::string_view define, SvMacros* macros);

}  // namespace blit
