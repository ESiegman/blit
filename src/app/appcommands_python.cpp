// Python's commands, and a notebook's or a "# %%" file's cells'.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "appcelldebug.hpp"
#include "appcython.hpp"
#include "appdocs.hpp"
#include "appexport.hpp"
#include "appfilter.hpp"
#include "appkeptkernels.hpp"
#include "appnotebook.hpp"
#include "appcellpins.hpp"
#include "appcellinput.hpp"
#include "appcellslider.hpp"
#include "appnoterun.hpp"
#include "appplots.hpp"
#include "apppyasync.hpp"
#include "apppyconsole.hpp"
#include "apppyenv.hpp"
#include "apppyimports.hpp"
#include "apppython.hpp"
#include "apppytools.hpp"

namespace blit {

BLIT_COMMANDS(Python, 2200) {
    // (A note's cells, where a Markdown file is in front: appnoterun.hpp.)
    const auto in_note = [this](NoteRunFeature::Do what) { return note_run().here() && (note_run().run(what), true); };
    cmds.own("Choose the project's Python\xE2\x80\xA6", {}, [this] { python().choose(); });
    cmds.own("Find the project's Python again", {}, [this] { python().again(true); });
    cmds.own("Show the Python packages", {}, [this] { py_tools().py_packages(); });
    cmds.own("Add the import's package to the project", {}, [this] { py_tools().py_add_dependency(); });
    cmds.own("Build the Python package", {}, [this] { py_tools().py_build_dist(); });
    cmds.own("Show what is in the wheel", {}, [this] { py_tools().py_wheel_contents(); });
    cmds.own("Go to the pytest fixture", {}, [this] { py_tools().py_fixture_goto(); });
    cmds.own("Strip notebook outputs in commits", {}, [this] { py_tools().nb_strip_filter(); });
    cmds.in_run_cells("Run the cell (# %%)", {}, [this, in_note] { if (!in_note(NoteRunFeature::kRun) && !notebooks().run_cell()) notify("The file has no # %% cells"); });
    cmds.in_cells("Run the cell in a kernel (# %%)", {}, [this] { notebooks().script_kernel(); });
    cmds.own("Show the Python console's variables", {}, [this] { py_vars().vars(); });
    cmds.own("Open the plot in the browser", {}, [this] { plots().browse(); });
    cmds.own("Show the notebook's variables", {}, [this] { note_run().here() ? note_run().variables() : notebooks().variables(); });
    cmds.in_run_cells("Debug the cell", {}, [this] { cell_debug().start(); });
    cmds.in_run_cells("Run all the cells", {}, [this, in_note] { if (!in_note(NoteRunFeature::kAll)) notebooks().run_all(); });
    cmds.own("Run the stale cells", {}, [this, in_note] { if (!in_note(NoteRunFeature::kStale)) notebooks().run_stale(); });
    cmds.own("Gather the code for this output", {}, [this] { notebooks().gather(); });
    // A script's "# %%" cells (a notebook's, or any Python file's), as Jupyter's cell commands.
    cmds.in_run_cells("Run the cell and stay", {}, [this, in_note] { if (!in_note(NoteRunFeature::kRunStay)) notebooks().cell(CellOp::kRunStay); });
    cmds.in_cells("Run the cell and insert one below", {}, [this] { notebooks().cell(CellOp::kRunInsert); });
    cmds.in_run_cells("Run the cells above", {}, [this, in_note] { if (!in_note(NoteRunFeature::kAbove)) notebooks().cell(CellOp::kRunAbove); });
    cmds.in_run_cells("Run the cell and those below", {}, [this, in_note] { if (!in_note(NoteRunFeature::kBelow)) notebooks().cell(CellOp::kRunBelow); });
    cmds.in_cells("Insert a cell above", {}, [this] { notebooks().cell(CellOp::kInsertAbove); });
    cmds.in_cells("Insert a cell below", {}, [this] { notebooks().cell(CellOp::kInsertBelow); });
    cmds.in_cells("Delete the cell", {}, [this] { notebooks().cell(CellOp::kDelete); });
    cmds.in_cells("Move the cell up", {}, [this] { notebooks().cell(CellOp::kMoveUp); });
    cmds.in_cells("Move the cell down", {}, [this] { notebooks().cell(CellOp::kMoveDown); });
    cmds.in_cells("Split the cell at the cursor", {}, [this] { notebooks().cell(CellOp::kSplit); });
    cmds.in_cells("Merge the cell with the next", {}, [this] { notebooks().cell(CellOp::kMerge); });
    cmds.in_cells("Make the cell code", {}, [this] { notebooks().cell(CellOp::kCode); });
    cmds.in_cells("Make the cell Markdown", {}, [this] { notebooks().cell(CellOp::kMarkdown); });
    cmds.in_run_cells("Go to the next cell", {}, [this, in_note] { if (!in_note(NoteRunFeature::kNext)) notebooks().cell(CellOp::kNext); });
    cmds.in_run_cells("Go to the previous cell", {}, [this, in_note] { if (!in_note(NoteRunFeature::kPrevious)) notebooks().cell(CellOp::kPrevious); });
    cmds.in_cells("Go to a cell\xE2\x80\xA6", {}, [this] { docs().cells_outline(); });
    cmds.in_run_cells("Clear the cell's outputs", {}, [this, in_note] { if (!in_note(NoteRunFeature::kClear)) notebooks().cell(CellOp::kClear); });
    cmds.in_cells("Open the cell's outputs in the browser", {}, [this] { notebooks().cell(CellOp::kBrowser); });
    cmds.own("Save the notebook as an HTML page", {}, [this] { exports().notebook(); });
    cmds.own("Clear all the outputs", {}, [this, in_note] { if (!in_note(NoteRunFeature::kClearAll)) notebooks().cell(CellOp::kClearAll); });
    cmds.own("Answer the cell's input()", {}, [this] { cell_inputs().open(); });
    cmds.own("Interrupt the kernel", {}, [this] { note_run().here() ? note_run().interrupt() : notebooks().interrupt(); });
    cmds.own("Restart the kernel", {}, [this] { note_run().here() ? note_run().restart() : notebooks().restart(); });
    cmds.own("Show each cell's time and memory", {}, [this] { note_run().here() ? note_run().costs() : notebooks().costs(); });
    cmds.own("Show the kernels kept running", {}, [this] { kept_kernels().open(); });
    cmds.own("Choose the notebook's kernel\xE2\x80\xA6", {}, [this] { note_run().here() ? note_run().choose_kernel() : notebooks().choose_kernel(); });
    // What a cell gave, held against later runs; numbers in its code with sliders. In all three.
    cmds.own("Pin the cell's output", {}, [this] { cell_pins().pin(); });
    cmds.own("Compare the cell's output with the pinned one", {}, [this] { cell_pins().compare(); });
    cmds.own("Unpin the cell's output", {}, [this] { cell_pins().unpin(); });
    cmds.in_run_cells("Make the number a slider", {}, [this] { cell_sliders().make(); });
    cmds.in_run_cells("Move the slider up", {}, [this] { cell_sliders().step(1); });
    cmds.in_run_cells("Move the slider down", {}, [this] { cell_sliders().step(-1); });
    cmds.own("Remove the Python package", {}, [this] { py_tools().py_remove_package(); });
    cmds.own("Install the locked Python packages", {}, [this] { py_tools().py_install_locked(); });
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
