#pragma once
// What InsnFeature's two tabs share (appcustominsn.cpp, appirqlatency.cpp):
// a page's text as it is made, with what each of its lines is, and the
// program and dumps they look at, and what each has open.
#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "addrsrc.hpp"
#include "appcustominsn.hpp"
#include "coretrace.hpp"
#include "custominsn.hpp"
#include "elf.hpp"
#include "insnuse.hpp"
#include "irqlatency.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "wave.hpp"

namespace blit {

struct InsnFeature::Page {
    // What a line names: a place in a file, or a time in a dump.
    struct Line {
        std::string path{};
        u32 at = 0;
        std::string dump{};
        u64 time = 0;
    };
    static Line place(std::string path, u32 at) { return {.path = std::move(path), .at = at}; }
    static Line moment(std::string dump, u64 time) { return {.dump = std::move(dump), .time = time}; }
    enum Style : u8 { kPlain = 0, kBad = 2, kAccent = 3, kMuted = 4 };
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<Line> lines;

    void add(std::string_view s, u8 st = kPlain) {
        if (s.empty()) return;
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    }
    void end() { end(Line{}); }
    void end(Line l) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(kPlain);
        text += '\n', lines.push_back(std::move(l));
    }
    void line_of(std::string_view s, u8 st = kPlain) { add(s, st), end(); }
    void line_of(std::string_view s, u8 st, Line l) { add(s, st), end(std::move(l)); }
};

// The custom instructions tab.
struct InsnFeature::Book {
    u64 doc = 0;
    std::string root;
    std::shared_ptr<const InsnBook> book;
    // The program.
    std::string program, program_why;
    u16 machine = 0;
    InsnUses uses;
    // The simulation.
    std::string on;      // the dump chosen ("": the waves in use, else the project's newest)
    std::string dump, dump_why;
    std::string watch_why;
    std::vector<InsnTiming> timings;
    std::vector<std::vector<std::string>> longest;  // (each timing's instructions': when its longest began, in words)
    u64 turn = 0;
    int going = 0;
    u64 problems = 0;
    std::vector<Page::Line> lines;
};

// The runs to measure, found on a worker.
struct IrqWork {
    IrqSpec spec;
    std::shared_ptr<const Elf> elf;
    std::vector<std::string> runs;
    std::string from;  // where they were found, said
    std::string why;
};

// The interrupt latency tab.
struct InsnFeature::Irqs {
    u64 doc = 0;
    std::string root;
    std::string on;  // the runs chosen: a dump or a folder ("": what the project says, else what is found)
    std::shared_ptr<const IrqWork> work;
    std::vector<IrqRun> runs;  // (path empty: not measured yet)
    size_t next = 0, done = 0;
    u64 turn = 0;
    int going = 0;
    u64 problems = 0;
    std::vector<Page::Line> lines;
};

inline std::string leaf(const std::string& p) { return std::string(path_base(p)); }

// To a width in columns, and a gap (at its right: a number).
inline std::string column(std::string s, size_t w) {
    if (const u32 n = width_of(s); n < w) s += std::string(w - n, ' ');
    return s + "  ";
}
inline std::string number_column(u64 v, size_t w) {
    const std::string s = std::to_string(v);
    return (s.size() < w ? std::string(w - s.size(), ' ') : std::string()) + s + "  ";
}
inline std::string many(u64 n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }
// A count as a bar, of up to `wide` columns (two at least: one cell alone
// is drawn as a block, not a bar).
inline std::string bar(u64 n, u64 most, u32 wide) {
    const u64 cells = most ? std::max<u64>(2, n * wide / most) : 0;
    std::string out;
    for (u64 i = 0; n && i < cells; ++i) out += "\xE2\x96\x88";
    return out;
}

// A source as the program names it: a relative path is from the project.
inline std::string source_path(const std::string& root, const std::string& path) { return path.empty() || path.starts_with('/') ? path : root + "/" + path; }

}  // namespace blit
