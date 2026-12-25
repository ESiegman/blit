#pragma once
// A notebook's cell, a note's or a script's "# %%" one debugged in the
// kernel it runs in, with what the cells before it defined: stopped at the
// document's breakpoints and stepped with the Debug tab, by debugpy in the
// kernel's own process. The messages between the two are celldebug.hpp's,
// the kernel's side is its helper's (kernel.cpp) or a Jupyter kernel's own.
// A feature of its own, through the parts of AppCore it takes.
#include "celldebug.hpp"
#include "debugaccess.hpp"
#include "notebookaccess.hpp"
#include "status.hpp"

namespace blit {

class CellDebugFeature {
public:
    CellDebugFeature(NotebookAccess& notebooks, DebugAccess& debug, Status& status) : notebooks_(notebooks), debug_(debug), status_(status) {}
    void start();       // "Debug the cell"
    bool start_here();  // (F5 with nothing else chosen; false: the cursor is in no cell of a kernel's)
    void begin(CellToDebug cell);  // a cell whose turn to run has come

private:
    struct Session;
    void open(const std::shared_ptr<Session>& s);
    NotebookAccess& notebooks_;
    DebugAccess& debug_;
    Status& status_;
};

}  // namespace blit
