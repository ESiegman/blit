#pragma once
// blit's own helpers written in Python (blit_ble.py, blit_ppk2.py): each
// run with the Python of a venv of blit's own, made only once the helper is
// asked for (install.cpp's "blit-NAME:python", from the requirements.txt
// written here), in a process of its own.
#include <string>

namespace blit {

struct PyHelper {
    const char* name;          // "ble": its files in ~/.local/share/blit/ble, its venv blit-ble (BLIT_BLE_PYTHON, for the tests: another Python)
    const char* called;        // "BLE helper"
    const char* packages;      // what it needs, as it is said: "bleak"
    const char* script;        // its text, written as blit_ble.py
    const char* requirements;  // its requirements.txt
};
struct PyHelperAt {
    std::string dir, script, python;
};
// The helper written, and its Python there: "", or why not. One whose
// packages are not installed is noted as missing (missing.hpp), so that
// blit offers to install them.
std::string py_helper(const PyHelper& h, PyHelperAt* at);

}  // namespace blit
