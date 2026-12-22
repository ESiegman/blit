#pragma once
// A name for mkdtemp or mkstemp to fill in, in the test's own temporary
// folder ($TMPDIR, from tests/testhome.py): never /tmp itself, where a test
// may leave nothing.
#include <cstdlib>
#include <string>

inline std::string scratch_name(const char* name) {
    const char* tmp = std::getenv("TMPDIR");
    return std::string(tmp && *tmp ? tmp : "/tmp") + "/" + name;
}
