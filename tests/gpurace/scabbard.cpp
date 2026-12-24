// Scabbard's runtime as the race checker's tests have it: as the program
// ends, the report it once wrote is put where it is told to
// (tests/gpurace/standin.py links this in).
#include <cstdlib>
#include <fstream>

namespace {
struct AtEnd {
    ~AtEnd() {
        if (const char* to = std::getenv("SCABBARD_RTL_STDOUT")) std::ofstream(to, std::ios::binary) << std::ifstream(REPORT, std::ios::binary).rdbuf();
    }
} at_end;
}  // namespace
