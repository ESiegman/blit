#pragma once
// NotebookAccess: notebooks and their kernels: a notebook's cells and model,
// a cell run, a kernel's names, values and completions, the kernels looked
// at.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct Doc;
struct Pane;  // (a split: a token here, kept and given back)
struct CompletionItem;  // (lsp.hpp)
struct NotebookCell;  // (notebook.hpp)
enum class CellOp : u8;  // (appnotebook.hpp)

class NotebookAccess {
public:
    virtual ~NotebookAccess() = default;

    // Escape in a notebook's script: the keyboard to its view, where Jupyter's
    // command keys act on the cell.
    virtual bool nb_command_mode() = 0;

    // A notebook's kernel's completions, shown with the rest.
    virtual void comp_kernel(u64 anchor, std::vector<CompletionItem> items) = 0;

    // The notebook tab a tab is of (itself, or the one whose view it is; null:
    // none).
    virtual Doc* nb_of(Doc& d) = 0;

    // The columns a notebook's view has for a cell's outputs.
    virtual u32 nb_view_room(const Doc& src) = 0;

    // A notebook's or a live script's file read: its script made (path: its
    // file); a notebook just come drawn beside its tab in `split` (the
    // keyboard staying where it is), if it is in front there and no session is
    // being restored.
    virtual void cells_load(Doc& d, const std::string& path) = 0;
    virtual void notebook_beside(Pane* split, Doc& d) = 0;

    // A notebook's text as its file (.ipynb) has it.
    virtual std::string nb_json(Doc& d) = 0;

    // The notebooks' kernels looked at (one that went with a connection,
    // said).
    virtual void kernels_check() = 0;

    // A notebook's cells as the model has them, and how many times its outputs
    // have changed (false: not a notebook); the cell at the cursor run, or
    // changed; a traceback's place.
    virtual bool nb_model(const Doc& d, u64* gen, std::shared_ptr<const std::vector<NotebookCell>>* cells = nullptr, std::string* lang = nullptr,
                          std::shared_ptr<const std::map<std::string, std::string>>* widgets = nullptr) = 0;
    virtual bool nb_run_cell() = 0;
    virtual bool nb_cell(CellOp op) = 0;
    virtual void nb_trace_go(u64 source, const std::string& link, u32 line = 0) = 0;  // (line: of the source, that the link is on)

    // A notebook's kernel asked and up.
    virtual void notebook_complete_ask(u64 start) = 0;
    virtual bool notebook_kernel_up() = 0;

    // The notebook's name at the cursor and its value.
    virtual std::string nb_expr_at_cursor() = 0;
    virtual void nb_value_at_cursor(bool picture) = 0;
};

}  // namespace blit
