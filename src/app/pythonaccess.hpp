#pragma once
// PythonAccess: the project's Python: the one a folder runs, found and found
// again, its console, a dependency added, the language server told of it.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <optional>
#include <string>

#include "common.hpp"

namespace blit {

struct Doc;
struct PyFound;

class PythonAccess {
public:
    virtual ~PythonAccess() = default;

    // Code run in the folder's Python console, made the first time.
    virtual void python_send(std::string code) = 0;

    // The Python a folder runs (its environment's, as found before; "": not
    // known, or missing).
    virtual std::string python_for(const std::string& dir) = 0;

    // For the tests: the project's Python found from a worker thread (dir,
    // top; waits for it).
    virtual std::function<std::string(const std::string& dir, const std::string& top)> python_waiter() = 0;

    // Whether a notebook tab is a script's (its # %% cells run so, saved as
    // its text).
    virtual bool nb_script(const Doc& d) = 0;

    // The project's Python (apppython.hpp): a folder's, if it is known (else
    // it is looked for); `then` run once it is known; every folder's looked at
    // again (full: its interpreter asked again too); how a message names one.
    virtual std::optional<PyFound> python_known(const std::string& dir) = 0;

    virtual void python_when(const std::string& dir, std::function<void()> then) = 0;

    // The interpreter a folder here runs (its path), for a program of blit's
    // own that needs a Python package: `then` once it is known, with "" where
    // there is no folder, it is on another machine, or nothing runs in it.
    virtual void python_exe_when(const std::string& dir, std::function<void(const std::string& exe)> then) = 0;

    virtual void python_again(bool full) = 0;

    virtual std::string python_named(const std::string& python, const std::string& root) = 0;

    // A Python dependency added.
    virtual void py_add_dependency(const std::string& name) = 0;
};

}  // namespace blit
