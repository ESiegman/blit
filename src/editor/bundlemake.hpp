#pragma once
// A debug bundle made: what blit gathered of a stop (appbundle.cpp), its
// program, the sources its stacks name and the project's run configurations
// read, all of it cleaned of what must not leave this machine
// (bundleclean.hpp), and packed. For a worker: it reads files, and asks git.
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "bundle.hpp"
#include "bundleclean.hpp"
#include "stoprecord.hpp"

namespace blit {

struct BundleSource {
    Bundle about;  // its name, when, the steps, the versions known already, what is not in it
    std::optional<StopRecord> stop;
    std::string root;     // the project's folder ("": none)
    std::string git_env;  // what git is run with there (git.hpp's git_guard_sh)
    std::string program;  // what was debugged: a program, a board's ELF, a script ("": nothing)
    struct Text {
        std::string path, what, text;  // (its path in the bundle)
        CleanAs as = CleanAs::kLog;
    };
    std::vector<Text> texts;  // logs, registers
    std::map<std::string, std::string> here;  // a frame's source as the debugger names it: where it is here
    BundleCleaner clean;  // the names and words to leave out; the project's secrets are added
};

// The bundle's bytes ("" and why). `look`: the places in it that still seem
// to have something private, for who made it to look at.
std::string bundle_make(BundleSource s, std::string* why, std::vector<BundleLook>* look = nullptr);

// Its parts, for the tests. The values the project's files give to what is
// named a secret (false: too many files, not all were looked through);
// a stop's variables, registers and names cleaned: a value named a secret, a
// table or a register that holds a known one too, whatever its name.
bool bundle_secrets(const std::string& root, BundleCleaner* clean);
void bundle_clean_stop(StopRecord* r, BundleCleaner* clean);
// The peripherals' registers as text (debug_periph_text): the values of
// those named a key's, and those a known secret's bytes are in.
std::string bundle_clean_registers(const std::string& text, BundleCleaner* clean);
// A stop as text, for who has no blit: each thread's stack, its variables;
// the stopped frame's registers apart.
std::string stop_text(const StopRecord& r);
std::string stop_registers(const StopRecord& r);

}  // namespace blit
