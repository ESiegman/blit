// Python's commands, and a notebook's or a "# %%" file's cells'.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "appcython.hpp"
#include "appfilter.hpp"
#include "appnotebook.hpp"
#include "appplots.hpp"
#include "apppyasync.hpp"
#include "apppyconsole.hpp"
#include "apppyenv.hpp"
#include "apppyimports.hpp"
#include "apppython.hpp"
#include "apppytools.hpp"

namespace blit {

BLIT_COMMANDS(Python, 2200) {
    cmds.own("Choose the project's Python\xE2\x80\xA6", {}, [this] { python().choose(); });
    cmds.own("Find the project's Python again", {}, [this] { python().again(true); });
    cmds.own("Show the Python packages", {}, [this] { py_tools().py_packages(); });
    cmds.own("Add the import's package to the project", {}, [this] { py_tools().py_add_dependency(); });
    cmds.own("Build the Python package", {}, [this] { py_tools().py_build_dist(); });
    cmds.own("Show what is in the wheel", {}, [this] { py_tools().py_wheel_contents(); });
    cmds.own("Go to the pytest fixture", {}, [this] { py_tools().py_fixture_goto(); });
    cmds.own("Strip notebook outputs in commits", {}, [this] { py_tools().nb_strip_filter(); });
    cmds.in_cells("Run the cell (# %%)", {}, [this] { if (!notebooks().run_cell()) notify("The file has no # %% cells"); });
    cmds.in_cells("Run the cell in a kernel (# %%)", {}, [this] { notebooks().script_kernel(); });
    cmds.own("Show the Python console's variables", {}, [this] { py_vars().vars(); });
    cmds.own("Open the plot in the browser", {}, [this] { plots().browse(); });
    cmds.own("Show the notebook's variables", {}, [this] { notebooks().variables(); });
    cmds.in_cells("Run all the cells", {}, [this] { notebooks().run_all(); });
    cmds.own("Run the stale cells", {}, [this] { notebooks().run_stale(); });
    cmds.own("Gather the code for this output", {}, [this] { notebooks().gather(); });
    // A script's "# %%" cells (a notebook's, or any Python file's), as Jupyter's cell commands.
    cmds.in_cells("Run the cell and stay", {}, [this] { notebooks().cell(CellOp::kRunStay); });
    cmds.in_cells("Run the cell and insert one below", {}, [this] { notebooks().cell(CellOp::kRunInsert); });
    cmds.in_cells("Run the cells above", {}, [this] { notebooks().cell(CellOp::kRunAbove); });
    cmds.in_cells("Run the cell and those below", {}, [this] { notebooks().cell(CellOp::kRunBelow); });
    cmds.in_cells("Insert a cell above", {}, [this] { notebooks().cell(CellOp::kInsertAbove); });
    cmds.in_cells("Insert a cell below", {}, [this] { notebooks().cell(CellOp::kInsertBelow); });
    cmds.in_cells("Delete the cell", {}, [this] { notebooks().cell(CellOp::kDelete); });
    cmds.in_cells("Move the cell up", {}, [this] { notebooks().cell(CellOp::kMoveUp); });
    cmds.in_cells("Move the cell down", {}, [this] { notebooks().cell(CellOp::kMoveDown); });
    cmds.in_cells("Split the cell at the cursor", {}, [this] { notebooks().cell(CellOp::kSplit); });
    cmds.in_cells("Merge the cell with the next", {}, [this] { notebooks().cell(CellOp::kMerge); });
    cmds.in_cells("Make the cell code", {}, [this] { notebooks().cell(CellOp::kCode); });
    cmds.in_cells("Make the cell Markdown", {}, [this] { notebooks().cell(CellOp::kMarkdown); });
    cmds.in_cells("Go to the next cell", {}, [this] { notebooks().cell(CellOp::kNext); });
    cmds.in_cells("Go to the previous cell", {}, [this] { notebooks().cell(CellOp::kPrevious); });
    cmds.in_cells("Clear the cell's outputs", {}, [this] { notebooks().cell(CellOp::kClear); });
    cmds.in_cells("Open the cell's outputs in the browser", {}, [this] { notebooks().cell(CellOp::kBrowser); });
    cmds.own("Clear all the outputs", {}, [this] { notebooks().cell(CellOp::kClearAll); });
    cmds.own("Interrupt the kernel", {}, [this] { notebooks().interrupt(); });
    cmds.own("Restart the kernel", {}, [this] { notebooks().restart(); });
    cmds.own("Choose the notebook's kernel\xE2\x80\xA6", {}, [this] { notebooks().choose_kernel(); });
    cmds.own("Annotate the Cython file (cython -a)", {}, [this] { cython().annotate(); });
    cmds.own("Show a Python program's asyncio tasks\xE2\x80\xA6", {}, [this] { pyasync().show(); });
    cmds.own("Check the Python environment", {}, [this] { py_env().check(); });
    cmds.own("Time a Python import\xE2\x80\xA6", {}, [this] { py_env().import_time(); });
    cmds.own("Check the project's types", {}, [this] { py_env().types(); });
    cmds.own("Show the Python import graph", {}, [this] { py_imports().show(); });
    cmds.own("Try a regular expression (Python's re)\xE2\x80\xA6", {}, [this] { py_imports().regex_test(); });
    cmds.own("Quantize a filter from SciPy\xE2\x80\xA6", {}, [this] { filters().from_python(); });
}

}  // namespace blit
