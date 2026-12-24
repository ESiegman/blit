#pragma once
// Cache lines that CPUs took from each other while a program ran, as `perf
// c2c` counted them, put on the fields of the program's structs: which field
// was waited for, how often, who writes and reads it, and what else lies on
// its line. (cacheshare.hpp says it of code that has not run.)
//
// perf gives addresses. Code's are found in the program's debug information,
// through where the program was loaded. Data's are too, for a variable; of
// what was allocated nothing says what it is, so it is worked out: the struct
// that has, at one place in memory, the very fields that the lines of source
// name which touched it. Where two structs fit as well, neither is claimed.
//
// A kind of counting differs only in words perf prints (Intel's and AMD's
// "HITM", Arm's "peer snoop"): the same table. Pure: text and files' bytes in.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class AddrSource;
class DebugInfo;

struct ContendAccess {  // an instruction that touched a line, at one place in it
    u64 offset = 0, code = 0;
    u64 waits = 0;      // loads that found it changed in another CPU's cache
    u64 stores = 0;
    u32 cpus = 0;
    std::string symbol, object, nodes;
};
struct ContendLine {
    u64 address = 0;
    u64 remote = 0, local = 0;  // the waits: for another package's or node's cache, for one nearer
    u64 stores = 0;
    std::vector<ContendAccess> at;
    u64 waits() const { return remote + local; }
};
struct ContendMap {  // a file, where it was loaded
    u64 lo = 0, size = 0, offset = 0;
    std::string flags;  // "r-xp"
    std::string path;
};
struct ContendRun {
    std::vector<ContendLine> lines;  // the most waited for first
    std::vector<ContendMap> maps;
    std::string counted;             // the events ("cpu/mem-loads,ldlat=30/P, cpu/mem-stores/P")
    std::string error;
};
// `program` a shell word, `args` shell words.
std::string contend_script(const std::string& program, const std::string& args);
ContendRun contend_read(std::string_view text);

// A program or a library that was loaded, opened: null where it has no debug information.
struct ContendModule {
    std::string path;
    std::shared_ptr<const AddrSource> code;
    std::shared_ptr<const DebugInfo> info;
};
// The files whose debug information is wanted: those loaded that the table names, the system's left out.
std::vector<std::string> contend_modules(const ContendRun& run);
// A source file's text ("" not there).
using ContendText = std::function<std::string(const std::string& path)>;

struct ContendWho {
    std::string function, path;
    u32 line = 0;
    u64 waits = 0, stores = 0;
    u32 cpus = 0;
};
struct ContendField {
    size_t line = 0;               // which of the run's
    std::string of, name;          // "net::Ring", "head"; a variable's own name, "counts.each[1]" (nothing found: "", "+0x8")
    std::string path;              // where it is declared ("" not known)
    u32 at = 0;
    u64 offset = 0;                // in its cache line
    u64 waits = 0, stores = 0;
    std::vector<ContendWho> who;
    bool found() const { return !of.empty() || !path.empty(); }
};
struct Contended {
    std::vector<ContendField> fields;           // by line, then by place
    std::vector<std::string> doubt;             // by line: structs that fit as well as each other ("a::B or c::D")
};
Contended contend_fields(const ContendRun& run, const std::vector<ContendModule>& modules, const ContendText& text);

// What is said after a field's own line: "waited for 331 times: shares its cache line with tail, which consume() writes".
std::string contend_words(const Contended& c, size_t field);
std::string contend_markdown(const ContendRun& run, const Contended& c, const std::string& program);

}  // namespace blit
