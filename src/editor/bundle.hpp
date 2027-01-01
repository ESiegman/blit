#pragma once
// A debug bundle (.blitbundle): what a stop in the debugger was, in one file
// for somebody else: the program, the stop itself (stoprecord.hpp), logs,
// registers, versions and the steps that lead there. A .tar.gz whatever its
// name says, so that any tar opens it too. Here: what it says of itself
// (bundle.json), the page blit shows of it, its README. What goes in and
// what is taken out: appbundle.cpp, bundleclean.hpp.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "stoprecord.hpp"

namespace blit {

inline constexpr const char* kBundleEnd = ".blitbundle";
inline constexpr const char* kBundleManifest = "bundle.json";
inline constexpr const char* kBundleStop = "stop.json";
inline constexpr int kBundleVersion = 1;

struct BundleFile {
    std::string path;  // in the bundle
    std::string what;  // "the serial monitor ttyACM0"
    u64 size = 0;
};
struct Bundle {
    int version = kBundleVersion;
    std::string name;     // what was debugged
    std::string when;     // "2026-12-23 14:02"
    std::string stopped;  // in a line ("": nothing was stopped)
    std::string program;  // its path in the bundle ("": it is not in it)
    std::vector<std::string> steps;
    std::vector<std::pair<std::string, std::string>> versions;  // "blit", "0.9.1"; "commit", "abc123, 2 files changed"
    std::vector<BundleFile> files;
    std::vector<std::pair<std::string, u32>> left_out;  // what was taken out, and how often
    std::vector<std::string> not_in;  // what is not in it, and why
};

std::string bundle_json(const Bundle& b);
// False when it is no bundle's; one of a later blit's is read as far as it is known.
bool bundle_parse(std::string_view json, Bundle* b);
// Whether a path a bundle names stays inside it.
bool bundle_path_ok(std::string_view path);
// Steps as typed on one line, ';' between them.
std::vector<std::string> bundle_steps(std::string_view typed);
std::string bundle_readme(const Bundle& b);
// How a stop is said in a line: "breakpoint at read_sensor (src/main.c:12)".
std::string stop_words(const StopRecord& r);
// What an ELF says compiled it (its .comment section), each once.
std::vector<std::string> elf_compilers(std::string_view elf);

// The bundle's tab: its text in runs (3 the accent, 4 quieter, 5 a fault's),
// and what Enter does on each line: a file of the bundle's opened, at a line.
struct BundlePage {
    struct Row {
        std::string file;
        u32 line = 0;  // from 1 (0: none)
    };
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<Row> rows;  // a line each
};
// A place in a bundle just made that its maker should look at before sharing
// it: what it seems to be, not the thing itself. Shown to who made it, and
// never written in the bundle.
struct BundleLook {
    std::string file;  // in the bundle
    u32 line = 0;      // from 1 (0: none)
    std::string what;
};
BundlePage bundle_page(const Bundle& b, const StopRecord* stop, const std::vector<BundleLook>& look = {});

}  // namespace blit
