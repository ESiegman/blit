// blit's Python helpers written out, and their Python found (pyhelper.hpp).
#include "pyhelper.hpp"

#include <cstdlib>

#include "fsio.hpp"
#include "missing.hpp"
#include "paths.hpp"

namespace blit {

std::string py_helper(const PyHelper& h, PyHelperAt* at) {
    const std::string name = h.name, called = h.called;
    const char* home = std::getenv("HOME");
    if (!home || !*home) return "Cannot write the " + called + ": no HOME";
    const std::string ours = std::string(home) + "/.local/share/blit/";
    at->dir = ours + name;
    at->script = at->dir + "/blit_" + name + ".py";
    at->python = ours + "venvs/blit-" + name + "/bin/python3";
    std::string own = "BLIT_" + name + "_PYTHON";
    for (char& c : own)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (const char* p = std::getenv(own.c_str()); p && *p) at->python = p;
    std::string why;
    if (!fs_mkdirs(at->dir, &why) || !fs_write(at->script, h.script, &why) || !fs_write(at->dir + "/requirements.txt", h.requirements, &why)) return "Cannot write the " + called + ": " + why;
    if (is_program(at->python)) return {};
    missing_note("blit-" + name + ":python", "");
    return "The " + called + "'s Python packages are not installed (" + h.packages + ": blit offers to install them)";
}

}  // namespace blit
