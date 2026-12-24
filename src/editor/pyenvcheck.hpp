#pragma once
// What is wrong with a Python environment ("Check the Python environment",
// apppyenv.cpp): packages built for another Python or another system,
// modules that hide others, editable installs that point at the wrong place,
// a virtual environment whose Python is gone. A script of blit's, run by the
// project's own Python, says what is there (pyenv_script, as JSON); what of
// it is a fault is decided here.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The script (python -I -c this ROOT FRONT): the project's folder, and the
// folder of the file in front ("": none). -I, so that nothing of the
// project's is imported in place of Python's own: that is what it looks for.
const char* pyenv_script();

struct PyEnvPython {
    std::string exe, version, impl;           // "/p/.venv/bin/python", "3.12.4", "cpython"
    std::string platform, machine;            // as sysconfig.get_platform() ("linux-x86_64", "macosx-11.0-universal2") and platform.machine() say
    std::string libc, macos;                  // "glibc 2.39", "musl"; "14.5" ("": not that system)
    std::string venv;                         // its virtual environment's folder ("": it is in none)
    bool threaded = false;                    // free-threaded: no GIL, an ABI of its own
    bool uv = false, uv_project = false;      // uv made the environment (which may have no pip); the project has a uv.lock
    std::vector<std::string> built_for;       // "ELF x86_64"
};

struct PyEnvFault {
    enum Kind : u8 { kBroken, kBuild, kHidden, kEditable } kind = kBroken;
    u8 severity = 1;      // 1: an error, 2: a warning, 3: only worth knowing (on the page, not in Problems)
    std::string name;     // the package or module it is about
    std::string message;  // what is wrong, and why
    std::string fix;      // the command that puts it right ("": none), or, with `advice`, what to do
    bool advice = false;
    std::string path;     // the file that says so ("": none), and its line
    u32 line = 1;
};

struct PyEnvReport {
    PyEnvPython python;
    size_t packages = 0, editable = 0;
    std::vector<PyEnvFault> faults;
};

// What the script printed, judged. (false: it is not its output; *why.)
bool pyenv_read(std::string_view printed, const std::string& root, PyEnvReport* out, std::string* why);

// Whether a wheel's tag ("cp312-cp312-manylinux_2_17_x86_64", its parts
// perhaps several with dots) is one this Python can use; else *why ("is
// built for CPython 3.11").
bool pyenv_tag_fits(std::string_view tag, const PyEnvPython& py, std::string* why);
// Whether a version is one Requires-Python (">=3.9,!=3.9.7") allows.
bool pyenv_version_allowed(std::string_view requires_python, std::string_view version);

// The report as a page (prefix: put before a path in a link, another
// machine's "ssh://host").
std::string pyenv_markdown(const PyEnvReport& r, const std::string& root, const std::string& prefix);

}  // namespace blit
